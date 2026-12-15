//! t_kinds BUILD_DIR -- what clarus-datac checks in the body of each kind of data file whose
//! layout is PACK's: language, charset, inventory, features, mouth, presets, setup, codes, table.
//! (The header is t_header's and the model is t_model's.)
//!
//! Every case is the fixture pack tests/vectors/pack/packs/all, which compiles, copied under the
//! build directory with one thing made wrong in it; the copy must be refused with a message that
//! names the file, the line where there is one, and the thing. Nothing wrong is tracked.
//!
//! Verifies bounds across kinds stored directly (docs/FORMATS.md; src/pack/schema.h): mouth rows
//! referencing missing/non-output sounds; setups for invalid presets, rates, or > 16 setups;
//! unknown code columns, reserved rows in the wrong file, duplicate rows, or category overflow.
//! Tagged [bound].
//!
//! The script's edits are sed scripts, kept here word for word and run by harness.sed.

const std = @import("std");
const Io = std.Io;
const harness = @import("harness");
const sed = harness.sed;

const base = "tests/vectors/pack/packs/all";

const Cases = struct {
    t: *harness.Test,
    datac: []const u8,
    /// The number of cases run.
    n: usize = 0,
    /// The number of copies made.
    k: usize = 0,
    /// The directory of the latest copy.
    d: []const u8 = "",

    /// A fresh copy of the fixture in a fixture pack's place, in `d`.
    fn copy(c: *Cases) !void {
        c.k += 1;
        c.d = c.t.fmt("{s}/c{d}/tests/vectors/pack/packs/x", .{ c.t.tmp, c.k });
        try c.t.makeDir(c.d);
        for (try c.t.filesIn(base, "")) |source| {
            try c.t.write(c.path(std.fs.path.basename(source)), try c.t.read(source));
        }
    }

    /// The path of a file of the copy.
    fn path(c: *const Cases, name: []const u8) []const u8 {
        return c.t.fmt("{s}/{s}", .{ c.d, name });
    }

    /// Runs `clarus-datac ARGS... FILES-OF-THE-COPY...` (in name order, as the shell's glob
    /// gives them).
    fn datacOver(c: *Cases, args: []const []const u8) !harness.Test.Result {
        var argv: std.ArrayList([]const u8) = .empty;
        try argv.append(c.t.arena, c.datac);
        try argv.appendSlice(c.t.arena, args);
        try argv.appendSlice(c.t.arena, try c.t.filesIn(c.d, ""));
        return c.t.run(argv.items, .{});
    }

    /// The files of the copy are refused, with a message that holds `fragment`.
    fn refuse(c: *Cases, what: []const u8, fragment: []const u8) !void {
        c.n += 1;
        const r = try c.datacOver(&.{"--check"});
        const out = c.t.fmt("{s}{s}", .{ r.stdout, r.stderr });
        if (r.status != 1) {
            c.t.report("FAIL {s}: exit status {s} where a refusal (1) was expected", .{ what, c.t.statusText(r.status, "none") });
            c.t.indent(out);
            return;
        }
        if (std.mem.find(u8, out, fragment) == null) {
            c.t.report("FAIL {s}: refused, but not for the reason expected ('{s}'):", .{ what, fragment });
            c.t.indent(out);
        }
    }

    /// The files of the copy are accepted.
    fn accept(c: *Cases, what: []const u8) !void {
        c.n += 1;
        const r = try c.datacOver(&.{"--check"});
        if (r.status != 0) {
            c.t.report("FAIL {s}: refused (status {s}):", .{ what, c.t.statusText(r.status, "none") });
            c.t.indent(c.t.fmt("{s}{s}", .{ r.stdout, r.stderr }));
        }
    }

    /// The fixture with `file` edited by the sed script `script` is refused for `fragment`.
    fn bad(c: *Cases, what: []const u8, fragment: []const u8, file: []const u8, script: []const u8) !void {
        try c.copy();
        try c.edit(file, script);
        try c.refuse(what, fragment);
    }

    /// The fixture with `line` appended to `file` is refused for `fragment`.
    fn add(c: *Cases, what: []const u8, fragment: []const u8, file: []const u8, line: []const u8) !void {
        try c.copy();
        try c.append(file, c.t.fmt("{s}\n", .{line}));
        try c.refuse(what, fragment);
    }

    /// Edits a file of the copy with a sed script.
    fn edit(c: *Cases, file: []const u8, script: []const u8) !void {
        const p = c.path(file);
        try c.t.write(p, try sed.run(c.t.arena, try c.t.read(p), script, .{}));
    }

    /// Appends bytes to a file of the copy.
    fn append(c: *Cases, file: []const u8, bytes: []const u8) !void {
        const p = c.path(file);
        try c.t.write(p, c.t.fmt("{s}{s}", .{ try c.t.read(p), bytes }));
    }

    fn remove(c: *Cases, file: []const u8) !void {
        try Io.Dir.cwd().deleteFile(c.t.io, c.path(file));
    }
};

pub fn main(init: std.process.Init) !void {
    var t = try harness.Test.init(init, "t_kinds");
    var c: Cases = .{ .t = &t, .datac = t.program("host/clarus-datac") };

    try c.copy();
    try c.accept("the fixture as it stands");

    // ---- language -------------------------------------------------------------------------------
    {
        const f = "language.tsv";
        try c.bad("a language word with a code-set byte", f ++ ":7: id is the published language word", f, "7s/0x00630000/0x00630100/");
        try c.bad("a tag that is not the file's language", f ++ ":8: tag 'zy' is not the file's own language 'zz'", f, "8s/zz/zy/");
        try c.bad("a frame period of 3", f ++ ":9: period_ms is 5, or 1", f, "9s/5$/3/");
        try c.bad("an unknown encoding", f ++ ":10: encoding is cp1252, utf8-mapped or converter", f, "10s/cp1252/latin1/");
        try c.bad("an unknown dictionary volume", f ++ ":11: 'extra' is not one of the dictionary volumes", f, "11s/abbv/extra/");
        try c.bad("SSML features beyond a byte", f ++ ":12: ssml_features is", f, "12s/3$/256/");
        try c.bad("an unknown flag", f ++ ":13: 'loud' is not one of the language flags", f, "13s/quoted-first/loud/");
        try c.add("an unknown fact", f ++ ":14: 'colour' is not a fact of a language", f, "colour\tblue");
        try c.add("a fact twice", f ++ ":14: 'id' is given twice", f, "id\t0x00630000");
        try c.bad("no language word", f ++ ": the language's facts lack 'id'", f, "/^id\t/d");
        try c.bad("a period of 1 ms without the later lineage", "a period of 1 ms and the flag later-lineage go together", f, "9s/5$/1/");
        try c.bad("a converter with no romaniser", "encoding converter needs the flag romaniser", f, "10s/cp1252/converter/");
        try c.bad("a row of three fields", f ++ ":8: a row is a key, a tab and its value", f, "8s/$/\tmore/");
        try c.copy();
        try c.edit(f, "13s/$/ no-digits/");
        try c.accept("language flag no-digits");
        try c.copy();
        try c.edit(f, "13s/$/ tone-stress/");
        try c.accept("language flag tone-stress");
    }

    // ---- charset --------------------------------------------------------------------------------
    {
        const f = "charset.tsv";
        try c.bad("no row that names the columns", f ++ ":7: the first row names the columns", f, "7d");
        try c.bad("an unknown column", f ++ ":7: 'bass' is not a column of the alphabet", f, "7s/base/bass/");
        try c.bad("a column twice", f ++ ":7: column 'lower' is named twice", f, "7s/base/lower/");
        try c.bad("a row with a field too few", f ++ ":8: a row has the byte and 5 more fields", f, "8s/\t0x20$//");
        try c.bad("a byte that is none", f ++ ":8: '0x120' is not a byte", f, "8s/^0x20/0x120/");
        try c.bad("a surrogate for a scalar", f ++ ":8: 'U+D800' is not a Unicode scalar value", f, "8s/U+0020/U+D800/");
        try c.bad("a scalar not written as one", f ++ ":8: a scalar is written U+0041", f, "8s/U+0020/32/");
        try c.bad("an unknown class", f ++ ":8: 'blank' is not a class of character", f, "8s/space/blank/");
        try c.bad("an unknown flag", f ++ ":9: 'dictionary' is not a flag of a character", f, "9s/dict/dictionary/");
        try c.bad("a small letter that is no byte", f ++ ":10: lower is a byte", f, "10s/0x61/a/");
        try c.bad("two bytes for one scalar", "bytes 0x41 and 0x80 both stand for U+0041", f, "13s/U+20AC/U+0041/");
        try c.add("a column said twice of one byte, in two files", "charset-tidy.tsv:11: byte 0x09 already has its tidy", "charset-tidy.tsv", "0x09\t0x0A");
    }

    // ---- inventory ------------------------------------------------------------------------------
    {
        const f = "phones.tsv";
        try c.bad("a row that is neither", f ++ ":7: a row begins 'phoneme' or 'sound', not 'phone'", f, "7s/^phoneme/phone/");
        try c.bad("a symbol too long", f ++ ":7: a symbol is 1 to 5 bytes", f, "7s/\ta\t/\tabcdef\t/");
        try c.bad("a symbol twice", f ++ ":8: symbol 'a' is declared twice", f, "8s/\ti\t/\ta\t/");
        try c.bad("typable and report-only", f ++ ":11: symbol 'ng' cannot be both typable and report-only", f, "11s/report-only/typable report-only/");
        try c.bad("an unknown flag", f ++ ":9: 'typeable' is not a flag here", f, "9s/typable/typeable/");
        try c.copy();
        try c.append(f, "phoneme\tx\tnucleus typable second\n");
        try c.append("phones-features.tsv", "phoneme\tx\tvowel\theight=3 back=central voiced\n");
        try c.accept("a vowel flagged second, the second half of a two-vowel nucleus");
        try c.bad("second on a symbol that is no nucleus", f ++ ":9: symbol 't' is flagged second but is not a nucleus", f, "9s/typable/typable second/");
        try c.copy();
        try c.append(f, "phoneme\tI\ttypable trailing\n");
        try c.append("phones-features.tsv", "phoneme\tI\tvowel\theight=3 back=central voiced\n");
        try c.accept("a symbol flagged trailing, taken only after a short vowel");
        try c.bad("trailing on a nucleus", f ++ ":7: symbol 'a' is flagged trailing and is a nucleus", f, "7s/nucleus typable/nucleus typable trailing/");
        try c.bad("a sound's name too long", f ++ ":16: a sound's name is 1 to 4 bytes", f, "16s/\ttx\t/\ttxxxx\t/");
        try c.bad("the first sound not the pause", f ++ ":12: the pause is the first sound declared", f, "12s/pause/reply/");
        try c.bad("a second pause", f ++ ":13: the pause is the first sound declared", f, "13s/reply/pause/");
        try c.bad("a sound called _", f ++ ":16: '_' is how level files print the pause", f, "16s/\ttx\t/\t_\t/");
        try c.bad("a sound twice", f ++ ":14: sound 'a' is declared twice", f, "14s/\ti\t/\ta\t/");
        try c.bad("no sound at all", "an inventory has at least one symbol and the pause", f, "12,17d");
        try c.bad("a row of four fields", f ++ ":7: a row is 'phoneme' or 'sound', a symbol or a name, and flags", f, "7s/$/\tmore/");
    }

    // ---- features -------------------------------------------------------------------------------
    {
        const f = "phones-features.tsv";
        try c.copy();
        try c.remove("phones.tsv");
        try c.refuse("features with no inventory", f ++ ": features are said of an inventory, and no file of kind inventory was given");
        try c.bad("a symbol the inventory lacks", f ++ ":7: phoneme 'q' is not declared in the inventory", f, "7s/\ta\t/\tq\t/");
        try c.bad("a symbol said twice", f ++ ":8: phoneme 'a' already has its class and features", f, "8s/\ti\t/\ta\t/");
        try c.bad("an unknown class", f ++ ":9: 'plosive' is not a class of sound", f, "9s/stop/plosive/");
        try c.bad("an unknown place", f ++ ":9: 'place=nowhere' is not a feature", f, "9s/place=alveolar/place=nowhere/");
        try c.bad("a feature twice", f ++ ":7: 'voiced' is not a feature, or is given twice", f, "7s/voiced/voiced voiced/");
        try c.bad("the class pause for a sound that is not the pause", f ++ ":13: the class pause is the pause's", f, "13s/vowel/pause/");
        try c.bad("a sound with no class (totality)", f ++ ": sound 'tx' of the inventory has no class and features", f, "/^sound\ttx\t/d");
        try c.bad("a symbol with no class (totality)", f ++ ": symbol 'ng' of the inventory has no class and features", f, "/^phoneme\tng\t/d");
    }

    // ---- mouth ----------------------------------------------------------------------------------
    {
        const f = "mouth.tsv";
        try c.bad("[bound] a mouth row for a sound the inventory lacks", f ++ ":7: sound 'q' is not declared in the inventory", f, "7s/^a\t/q\t/");
        try c.add("[bound] a mouth row for a sound no reply names", f ++ ":11: sound 'tx' is never named by a reply", f, "tx\t1\t2\t3\t4\t5\t6\t7\t8");
        try c.add("[bound] a mouth row for the pause, which gets no reply here", f ++ ":11: sound '_' is never named by a reply", f, "_\t1\t2\t3\t4\t5\t6\t7\t8");
        try c.bad("a replied sound with no mouth row (totality)", f ++ ": sound 'n' is named by replies and has no mouth shape", f, "/^n\t/d");
        try c.bad("a mouth value beyond a byte", f ++ ":7: mouth value '256' is not a number from 0 to 255", f, "7s/\t200\t/\t256\t/");
        try c.bad("a mouth row twice", f ++ ":8: sound 'a' already has its mouth shape", f, "8s/^i\t/a\t/");
        try c.bad("seven mouth values", f ++ ":7: a row is a sound's name and the eight mouth values", f, "7s/\t40$//");
        try c.copy();
        try c.remove("phones.tsv");
        try c.remove("phones-features.tsv");
        try c.refuse("mouth shapes with no inventory", f ++ ": mouth shapes are said of an inventory");
    }

    // ---- presets --------------------------------------------------------------------------------
    {
        const f = "presets.tsv";
        try c.bad("a ninth voice", f ++ ":7: '9' is not a preset voice", f, "7s/^reported\t1\t/reported\t9\t/");
        try c.bad("a voice twice", f ++ ":8: reported voice 1 is given twice", f, "8s/^reported\t2\t/reported\t1\t/");
        try c.bad("a speed beyond its range", f ++ ":7: speed '251' is outside its published range 0..250", f, "7s/\t60\t70$/\t251\t70/");
        try c.bad("a gender beyond its range", f ++ ":7: gender '2' is outside its published range 0..1", f, "7s/^reported\t1\t0\t/reported\t1\t2\t/");
        try c.bad("a negative volume", f ++ ":7: volume '-1' is outside its published range 0..100", f, "7s/\t70$/\t-1/");
        try c.bad("a voice missing (totality)", f ++ ": intext voice 8 is missing", f, "/^intext\t8\t/d");
        try c.bad("numbers for the fresh voice", f ++ ":23: 'fresh' is followed by 'differs'", f, "23s/.*/fresh\tsame\t0\t10\t20\t30\t40\t50\t60\t70/");
        try c.add("the fresh voice twice", f ++ ":24: the fresh voice is given twice", f, "fresh\tsame");
        try c.bad("a fresh voice of its own in a language not of the later lineage", "'fresh differs' and a language that is not of the later lineage", f, "23s/same/differs/");
        try c.copy();
        try c.edit("language.tsv", "9s/5$/1/;13s/stress-2/later-lineage/");
        try c.refuse("a language of the later lineage whose fresh voice is the same", "'fresh same' and a language that is of the later lineage do not go together");
        try c.edit(f, "23s/same/differs/");
        try c.accept("a language of the later lineage whose fresh voice differs");
        try c.edit(f, "/^fresh/d"); // grep -v '^fresh'
        try c.refuse("a language of the later lineage with no word of its fresh voice", "'fresh same' and a language that is of the later lineage do not go together");
        try c.bad("a row that is none of the three", f ++ ":7: a row begins 'reported', 'intext' or 'fresh', not 'reporting'", f, "7s/^reported/reporting/");
        try c.bad("nine numbers", f ++ ":7: a row is 'reported' or 'intext', a voice 1..8 and the eight numbers", f, "7s/$/\t5/");
    }

    // ---- setup ----------------------------------------------------------------------------------
    {
        const f = "setup.tsv";
        try c.bad("[bound] a set-up for a voice that is no preset", f ++ ":7: this voice is none of the language's presets", f, "7s/^voice\t0\t10\t/voice\t0\t99\t/");
        try c.bad("[bound] a set-up at a rate that is not native", f ++ ":7: '22050' is not a native rate", f, "7s/\t8000$/\t22050/");
        try c.bad("[bound] a set-up at 16000 Hz", f ++ ":7: '16000' is not a native rate", f, "7s/\t8000$/\t16000/");
        try c.copy();
        const fixture = try t.read(base ++ "/" ++ f);
        {
            // Seventeen set-ups: the eight reported presets at both rates, and the eighth
            // in-text one.
            var text: std.ArrayList(u8) = .empty;
            try text.appendSlice(t.arena, try linesOf(&t, fixture, "1,6"));
            for ([_]u32{ 8000, 11025 }) |rate| {
                for (0..8) |v| {
                    try text.print(t.arena, "voice\t{d}\t{d}\t{d}\t{d}\t{d}\t{d}\t{d}\t{d}\t{d}\n", .{
                        v % 2, 10 + v, 20 + v, 30 + v, 40 + v, 50 + v, 60 + v, 70 + v, rate,
                    });
                    try text.appendSlice(t.arena, try sed.run(t.arena, try linesOf(&t, fixture, "8,10"), t.fmt("s/SR=8000/SR={d}/", .{rate}), .{}));
                }
            }
            try t.write(c.path(f), text.items);
        }
        try c.accept("sixteen set-ups: eight presets at two rates");
        try c.append(f, "voice\t1\t17\t27\t37\t47\t57\t68\t77\t8000\n");
        try c.append(f, try linesOf(&t, fixture, "8,10"));
        try c.refuse("[bound] a seventeenth set-up", f ++ ":71: a 17th set-up");
        try c.bad("a voice and rate twice", f ++ ":11: this voice at this rate already has a set-up", f, "11s/\t11025$/\t8000/;12s/SR=11025/SR=8000/");
        try c.bad("a setting missing", f ++ ":7: the set-up lacks the setting GV", f, "8s/ GV=60//");
        try c.bad("no volume", f ++ ":7: the set-up lacks its volume", f, "9d");
        try c.bad("a frame position with no value (totality)", f ++ ":7: the set-up lacks a value for frame position ATV", f, "10s/ ATV=[0-9]*//");
        try c.bad("a value for a position a track drives", f ++ ":10: F1 is driven by a track: the set-up has no value for it", f, "10s/$/ F1=500/");
        try c.bad("a value for the frame period", f ++ ":10: UI is the frame period", f, "10s/$/ UI=5/");
        try c.bad("a position twice", f ++ ":10: frame position ATV is given twice", f, "10s/$/ ATV=1/");
        try c.bad("a position the frame lacks", f ++ ":10: 'XYZ' is not a position of the frame", f, "10s/$/ XYZ=1/");
        try c.bad("a setting the synthesiser lacks", f ++ ":8: 'GX' is not a setting of the synthesiser", f, "8s/GV=60/GX=60/");
        try c.bad("a setting twice", f ++ ":8: the setting GV is given twice", f, "8s/$/ GV=61/");
        try c.bad("a rate that is not the set-up's own", f ++ ":7: the set-up was read at 8000 Hz and its SR is 11025", f, "8s/SR=8000/SR=11025/");
        try c.bad("nine formants", f ++ ":7: NF is the number of formants, 1 to 8", f, "8s/NF=5/NF=9/");
        try c.bad("rows before any voice", f ++ ":7: a set-up begins with its 'voice' row", f, "7d");
        try c.bad("a head size beyond its range", f ++ ":7: head size '101' is outside its published range 0..100", f, "7s/^voice\t0\t10\t/voice\t0\t101\t/");
        try c.bad("a value that is no number", f ++ ":9: the volume is one whole number", f, "9s/90/loud/");
        try c.copy();
        try c.remove("presets.tsv");
        try c.refuse("set-ups with no presets to hold them to", f ++ ": a set-up is that of one of the language's presets, and no file of kind presets was given");
    }

    // ---- codes ----------------------------------------------------------------------------------
    {
        const f = "codes.tsv";
        try c.bad("[bound] a column that is no code column", f ++ ":7: 'pause_ms' is not one of the segment tool's code and level columns", f, "7s/^p_type/pause_ms/");
        try c.bad("[bound] a duration under a made-up column", f ++ ":7: 'p_len' is not one of the segment tool's code and level columns", f, "7s/^p_type/p_len/");
        try c.add("[bound] a reserved row in a language's own file", f ++ ":11: 'nuclear-min' of column 'w_accent' is a reserved row: it belongs in codes-core.tsv", f, "w_accent\tnuclear-min\t3\tmade up");
        try c.add("[bound] a row of the language's own in the reserved file", "codes-core.tsv:8: 'content' of column 'w_type' is not a row shared code reads", "codes-core.tsv", "w_type\tcontent\t-1\tmade up");
        try c.add("[bound] a row twice in one file", f ++ ":11: category 'statement' of column 'p_type' is given twice", f, "p_type\tstatement\t1\tmade up");
        try c.copy();
        try t.write(c.path("codes-more.tsv"), try t.read(c.path(f)));
        try c.refuse("[bound] a row in two files", "codes.tsv:7: category 'statement' of column 'p_type' is given twice");
        try c.add("[bound] a reserved row twice", "codes-core.tsv:8: category 'nuclear-min' of column 'w_accent' is given twice", "codes-core.tsv", "w_accent\tnuclear-min\t3\tmade up");
        try c.copy();
        try c.append("codes-core.tsv", "w_accent\taccent-min\t3\tmade up\n");
        try c.accept("the least accent level equal to the nuclear one, the optional reserved row");
        try c.copy();
        try c.append("codes-core.tsv", "w_accent\taccent-min\t-2\tmade up\n");
        try c.accept("the least accent level below the nuclear one");
        try c.add("[bound] the least accent level above the nuclear one", "'accent-min' of column 'w_accent' is 4, above 'nuclear-min' (3): the nuclear level is an accent", "codes-core.tsv", "w_accent\taccent-min\t4\tmade up");
        try c.add("[bound] the optional reserved row in a language's own file", f ++ ":11: 'accent-min' of column 'w_accent' is a reserved row: it belongs in codes-core.tsv", f, "w_accent\taccent-min\t1\tmade up");
        try c.add("[bound] the optional reserved row twice", "codes-core.tsv:9: category 'accent-min' of column 'w_accent' is given twice", "codes-core.tsv", "w_accent\taccent-min\t1\tmade up\nw_accent\taccent-min\t2\tmade up");
        try c.bad("a name that begins clarus-", f ++ ":7: name 'clarus-stmt' is reserved", f, "7s/statement/clarus-stmt/");
        try c.bad("a reserved name in another column", f ++ ":10: name 'nuclear-min' is reserved", f, "10s/content/nuclear-min/");
        try c.copy();
        {
            var text: std.ArrayList(u8) = .empty;
            try text.appendSlice(t.arena, try linesOf(&t, try t.read(base ++ "/" ++ f), "1,6"));
            for (0..256) |i| try text.print(t.arena, "w_type\tc{d}\t{d}\tmade up\n", .{ i, i });
            try t.write(c.path(f), text.items);
        }
        try c.refuse("[bound] more rows than a plan has categories", f ++ ":262: more than 256 rows");
        try c.bad("a number that is none", f ++ ":7: 'one' is not a whole number", f, "7s/\t1\t/\tone\t/");
        try c.bad("no text that shows the number", f ++ ":7: a row is the tool's column, our name for the category", f, "7s/\tmade up$//");
        try c.bad("a name too long", f ++ ":7: a column is 1 to 11 printable characters and a name 1 to 15", f, "7s/statement/a-name-of-sixteen/");
    }

    // ---- table ----------------------------------------------------------------------------------
    {
        const f = "text-abbr.tsv";
        try c.bad("a row with a field too few", f ++ ":8: the row has 2 fields and the table has 3", f, "8s/\t1$//");
        try c.bad("a bad escape", f ++ ":8: field 2 has a bad escape", f, "8s/doctor/doc\\\\qtor/");
        try c.bad("an escape for the zero byte", f ++ ":8: field 2 has a bad escape", f, "8s/doctor/doc\\\\x00tor/");
        try c.copy();
        try Io.Dir.cwd().rename(c.path(f), Io.Dir.cwd(), c.path("text-Bad_Name.tsv"), t.io);
        try c.refuse("a file whose name cannot name a table", "text-Bad_Name.tsv: 'Bad_Name' cannot name a table");
        try c.copy();
        try c.edit(f, "s/^#: kind table$/#: kind table a-name-that-is-far-too-long/");
        try c.refuse("a table name too long for a section", "cannot name a table");
        // Two files of one table are merged; they must agree on the number of fields.
        try c.copy();
        const head = try linesOf(&t, try t.read(base ++ "/" ++ f), "1,6");
        try t.write(c.path("more-abbr.tsv"), t.fmt("{s}Qvs\tquevns\t1\n", .{head}));
        try c.accept("two files of one table");
        c.n += 1;
        const merged = t.tmpPath("merged.pack");
        const compiled = try c.datacOver(&.{ "-o", merged });
        const dump = if (compiled.ok()) try t.run(&.{ c.datac, "--dump", merged, "--as", "table:abbr" }, .{}) else null;
        if (dump != null and dump.?.ok()) {
            const text = dump.?.stdout;
            if (std.mem.count(u8, text, "\n") != 7 or !harness.hasLine(text, "Qvs\tquevns\t1")) {
                t.report("FAIL two files of one table: the rows of both are not in the pack:", .{});
                t.indent(text);
            }
        } else {
            t.report("FAIL two files of one table: not compiled", .{});
        }
        try t.write(c.path("more-abbr.tsv"), t.fmt("{s}Qvs\tquevns\n", .{head}));
        try c.refuse("two files of one table that disagree", "text-abbr.tsv:7: the row has 3 fields and the table has 2");
    }

    t.finish("t_kinds: {d} cases, each refused or accepted for its own reason", .{c.n});
}

/// Lines `range` ("FIRST,LAST", counted from 1) of `text`, as `sed -n 'FIRST,LASTp'` prints them.
fn linesOf(t: *const harness.Test, text: []const u8, comptime range: []const u8) ![]const u8 {
    return sed.run(t.arena, text, range ++ "p", .{ .quiet = true });
}
