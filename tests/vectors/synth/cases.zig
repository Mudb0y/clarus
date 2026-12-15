//! Frame files a frame player must accept or refuse: the cases t_refusals.zig holds clarus-synth
//! to, and the way of writing a frame file that t_player.zig uses for its own.
//!
//! Every case is a file, a mode and a status. The mode says how the player is run on the file:
//! `play` (--raw32 and --emit), `check` (--check), `wave` (-o), `split` (-o with --split). The
//! status is the exit status it must end with: 0 played; 2 the file is malformed or asks for
//! something outside the synthesiser's domain; 4 --check found a difference. The format line is
//! the head line that names the format, taken from clarus-synth --gen.

const std = @import("std");
const Allocator = std.mem.Allocator;

/// The 62 parameters of a row, in the order of the header row.
pub const names = "UI F0 AV OQ TL FL DI AH AF F1 B1 DF1 DB1 F2 B2 F3 B3 F4 B4 F5 B5 F6 B6 F7 B7 F8 B8 " ++
    "FNP BNP FNZ BNZ FTP BTP FTZ BTZ A1F A2F A3F A4F A5F A6F A7F A8F AB B1F B2F B3F B4F B5F B6F " ++
    "B7F B8F ANV A1V A2V A3V A4V A5V A6V A7V A8V ATV";

/// The ten settings of the head, as a file has them unless told otherwise.
pub const settings = "SR=11025 NF=5 RS=8 GV=0 GH=0 GF=0 G0=0 OS=0 time_scale=100 volume=100";

/// The three columns a row may have before its parameters.
pub const lead = "frame\toffset\tlength\t";

pub const Mode = enum { play, check, wave, split };

pub const Case = struct {
    name: []const u8,
    mode: Mode,
    status: u8,
    frames: []const u8,
};

/// One row of 62 values, nought but for the NAME=VALUE given (separated by spaces); no line end.
pub fn rowText(arena: Allocator, sets: []const u8) []const u8 {
    var out: std.ArrayList(u8) = .empty;
    var it = std.mem.tokenizeScalar(u8, names, ' ');
    var first = true;
    while (it.next()) |name| {
        if (!first) out.append(arena, '\t') catch oom();
        first = false;
        out.appendSlice(arena, valueOf(sets, name) orelse "0") catch oom();
    }
    return out.items;
}

/// The ten lines of the head, with the NAME=VALUE given in place of the usual ones.
pub fn headText(arena: Allocator, sets: []const u8) []const u8 {
    var out: std.ArrayList(u8) = .empty;
    var it = std.mem.tokenizeScalar(u8, settings, ' ');
    while (it.next()) |usual| {
        const eq = std.mem.findScalar(u8, usual, '=').?;
        const key = usual[0..eq];
        out.print(arena, "# {s}={s}\n", .{ key, valueOf(sets, key) orelse usual[eq + 1 ..] }) catch oom();
    }
    return out.items;
}

/// The header row of 62 names; no line end.
pub fn headerText(arena: Allocator) []const u8 {
    return replace(arena, names, " ", "\t");
}

/// The value the last NAME=VALUE of `sets` gives `key`, as awk's split and index find it.
fn valueOf(sets: []const u8, key: []const u8) ?[]const u8 {
    var value: ?[]const u8 = null;
    var it = std.mem.tokenizeAny(u8, sets, " \t\n");
    while (it.next()) |set| {
        const eq = std.mem.findScalar(u8, set, '=') orelse 0;
        if (std.mem.eql(u8, set[0..eq], key)) value = set[eq + 1 ..];
    }
    return value;
}

/// Every `needle` of `text` replaced, as sed's s///g and tr do.
pub fn replace(arena: Allocator, text: []const u8, needle: []const u8, with: []const u8) []const u8 {
    return std.mem.replaceOwned(u8, arena, text, needle, with) catch oom();
}

/// The first `n` tab-separated fields of a line, as cut -f1-N gives them.
pub fn fields(line: []const u8, n: usize) []const u8 {
    var end: usize = 0;
    var i: usize = 0;
    while (i < n) : (i += 1) {
        end = (std.mem.findScalarPos(u8, line, end, '\t') orelse return line) + 1;
    }
    return line[0 .. end - 1];
}

/// A frame file being written. Every call adds to its end and returns it, so that a file reads
/// as a chain of what it holds; `take` or `case` ends it and starts the next.
pub const Frames = struct {
    arena: Allocator,
    bytes: std.ArrayList(u8) = .empty,
    cases: std.ArrayList(Case) = .empty,

    pub fn init(arena: Allocator) Frames {
        return .{ .arena = arena };
    }

    /// Text as it is.
    pub fn raw(f: *Frames, text: []const u8) *Frames {
        f.bytes.appendSlice(f.arena, text) catch oom();
        return f;
    }

    /// One line.
    pub fn line(f: *Frames, text: []const u8) *Frames {
        return f.raw(text).raw("\n");
    }

    /// Text made as `std.fmt` makes it.
    pub fn print(f: *Frames, comptime format: []const u8, args: anytype) *Frames {
        f.bytes.print(f.arena, format, args) catch oom();
        return f;
    }

    /// The same line `n` times.
    pub fn repeat(f: *Frames, n: usize, text: []const u8) *Frames {
        for (0..n) |_| _ = f.line(text);
        return f;
    }

    /// The ten settings of the head, with the NAME=VALUE given in place of the usual ones.
    pub fn head(f: *Frames, sets: []const u8) *Frames {
        return f.raw(headText(f.arena, sets));
    }

    /// The header row: 62 names.
    pub fn header(f: *Frames) *Frames {
        return f.line(headerText(f.arena));
    }

    /// The header row with the three leading names: 65 in all.
    pub fn headerLead(f: *Frames) *Frames {
        return f.raw(lead).header();
    }

    pub fn open(f: *Frames) *Frames {
        return f.line("# open");
    }

    /// The usual head, the header row and `# open`, to which the body is then added.
    pub fn start(f: *Frames) *Frames {
        return f.head("").header().open();
    }

    /// One row, nought but for the NAME=VALUE given.
    pub fn row(f: *Frames, sets: []const u8) *Frames {
        return f.line(rowText(f.arena, sets));
    }

    /// Every line of the file so far ended with a carriage return before its line feed.
    pub fn crlf(f: *Frames) *Frames {
        const bytes = replace(f.arena, f.bytes.items, "\n", "\r\n");
        f.bytes = .empty;
        return f.raw(bytes);
    }

    /// The file, and an empty one to begin the next.
    pub fn take(f: *Frames) []const u8 {
        const bytes = f.bytes.items;
        f.bytes = .empty;
        return bytes;
    }

    /// The file made a case.
    pub fn case(f: *Frames, name: []const u8, mode: Mode, status: u8) void {
        const frames = f.take();
        f.cases.append(f.arena, .{ .name = name, .mode = mode, .status = status, .frames = frames }) catch oom();
    }
};

/// Every case, in order.
pub fn all(arena: Allocator, format: []const u8) []const Case {
    var f: Frames = .init(arena);
    const voiced = rowText(arena, "UI=5 F0=1000 AV=60 OQ=50");
    const silent = rowText(arena, "UI=5");
    const hdr = headerText(arena);
    const usual = headText(arena, "");

    // ---- files that play ------------------------------------------------------------------------
    f.start().line(voiced).case("ok-62", .play, 0);
    f.head("").headerLead().open().print("0\t0\t55\t{s}\n", .{voiced}).case("ok-65", .play, 0);
    f.line(format).line("# clarus=1").start().line(voiced).case("ok-format-line", .play, 0);
    f.line(format).line(format).start().line(voiced).case("ok-format-twice", .play, 0);
    f.start().line(voiced).crlf().case("ok-crlf", .play, 0);
    f.start().raw(voiced).case("ok-no-final-newline", .play, 0);
    f.start().print("{s}\t\n", .{voiced}).case("ok-tab-at-row-end", .play, 0);
    f.head("").line("").header().line("").open().line(" ").line(voiced).line("\t").line("")
        .case("ok-blank-lines", .play, 0);
    f.head("").line("# whatever=7").line("# just a comment").line("#").line("#x").line("# =3").line("## SR=8000")
        .line("# open").line("# configure NF=1").header().open().line(voiced).case("ok-head-commentary", .play, 0);
    f.raw(replace(arena, replace(arena, replace(arena, usual, "# SR", "#SR"), "# NF", "#  NF"), "# RS", "#\tRS"))
        .header().open().line(voiced).case("ok-head-spacing", .play, 0);
    f.head("SR=011025 NF=05 GV=-0").header().open().line(voiced).case("ok-head-leading-zeros", .play, 0);
    f.start().row("UI=05 F0=01000 AV=60 OQ=50 TL=-0").case("ok-leading-zeros", .play, 0);
    f.start().row("UI=5 F0=1000 AV=60 OQ=50 F1=2147483647 B1=-2147483648 F2=-2147483648 B2=2147483647 " ++
        "DF1=-2147483648 ATV=2147483647").case("ok-any-frequency", .play, 0);
    f.start().line(voiced).line("## a comment").line("##").line("##x").line("## open").line(voiced)
        .case("ok-comments", .play, 0);
    f.start().line(voiced).line("# close").line("# close").line("# open").line(voiced).line("# close")
        .case("ok-close-twice", .play, 0);
    f.head("").header().line("# close").open().line(voiced).case("ok-close-first", .play, 0);
    f.start().line(voiced).line("# close").line("#  open").line(voiced).line("#\tclose").line("#\topen").line(voiced)
        .case("ok-call-spacing", .play, 0);
    f.start().line(voiced).line("# configure").open().line(voiced).line("# configure NF=4").open().line(voiced)
        .line("# configure  NF=3 ").open().line(voiced).line("# configure\tSR=8000\tNF=2").open().line(voiced)
        .line("# configure SR=11025 NF=5 RS=-7 GV=-5 GH=6 GF=-7 G0=4 OS=0 time_scale=200").open().line(voiced)
        .case("ok-configure-forms", .play, 0);
    f.start().line(voiced).line("# create").line("# configure SR=8000 NF=4 RS=8 GV=0 GH=0 GF=0 G0=0 OS=0 time_scale=100")
        .open().line(voiced).line("# volume=100").line(voiced).case("ok-create", .play, 0);
    f.start().line(voiced).line("# create").line("# configure time_scale=100 OS=0 G0=0 GF=0 GH=0 GV=0 RS=8 NF=5 SR=11025")
        .line("# volume=100").open().line(voiced).case("ok-create-any-order", .play, 0);
    f.start().line("# volume=007").line(voiced).line("# volume=-150").line(voiced).line("# volume=2147483647").line(voiced)
        .line("# volume=-2147483648").line(voiced).line("# volume=0").line(voiced).case("ok-volume-forms", .play, 0);
    f.start().line("# utterance=1").line(voiced).line("# utterance=02").line(voiced).line("# utterance=3\tx")
        .line("# utterance=2 wave=direct").line("# utterance=2147483647").line(voiced).case("ok-utterance-forms", .play, 0);
    f.head("").header().case("ok-no-body", .play, 0);
    f.head("NF=8 RS=-32768 time_scale=0 GV=100000 GH=-100000 GF=100000 G0=-100000 OS=-2147483648 volume=-2147483648")
        .header().open().line(voiced).row("UI=2147483647").case("ok-settings-at-their-ends", .play, 0);
    f.head("NF=1 RS=32767 time_scale=100000 OS=2147483647 volume=2147483647").header().open()
        .row("UI=1 F0=1000 AV=60 OQ=50").case("ok-settings-at-their-ends-2", .play, 0);
    f.start().row("UI=5 F0=20 AV=60 OQ=0 DI=100").row("UI=5 F0=10000 AV=60 OQ=100 DI=0 TL=2147483647 FL=32767")
        .row("UI=5 AV=100000 AH=-100000 AF=100000 AB=100000 A1F=-100000 A2F=100000 A3F=-100000 A4F=100000 " ++
            "A5F=-100000 A6F=100000 A7F=-100000 A8F=100000")
        .row("UI=0 F0=500 AV=60 OQ=50").row("UI=1947").case("ok-frames-at-their-ends", .play, 0);
    // flutter up to the 821,217th sample of a run, and again after an open (38 x 21,465 = 815,670)
    f.start().repeat(38, rowText(arena, "UI=1947")).row("UI=503").row("UI=5 FL=1 F0=1000 AV=60 OQ=50")
        .row("UI=5 FL=0 F0=1000 AV=60 OQ=50").line("# close").open().row("UI=5 FL=1 F0=1000 AV=60 OQ=50")
        .case("ok-flutter-in-time", .play, 0);

    // ---- order (4.1) ----------------------------------------------------------------------------
    f.head("").header().line(voiced).case("order-row-before-open", .play, 2);
    f.start().line(voiced).line("# close").line(voiced).case("order-row-after-close", .play, 2);
    f.start().line(voiced).line("# configure").line(voiced).case("order-row-after-configure", .play, 2);
    f.start().line(voiced).open().case("order-open-while-open", .play, 2);
    f.start().line(voiced).line("# create").open().case("order-open-after-create", .play, 2);
    f.start().line(voiced).line("# create").line("# configure NF=4").open().case("order-configure-after-create-short", .play, 2);
    f.start().line(voiced).line("# create").line("# configure SR=11025 NF=5 RS=8 GV=0 GH=0 GF=0 G0=0 OS=0")
        .line("# configure time_scale=100").open().case("order-configure-after-create-in-two", .play, 2);
    f.start().line(voiced).line("# create").line(voiced).case("order-row-after-create", .play, 2);

    // ---- settings (4.1) -------------------------------------------------------------------------
    for ([_][]const u8{
        "SR=22050",   "SR=0",      "SR=8001",       "SR=-11025",         "NF=0",       "NF=9",       "NF=-1",
        "RS=32768",   "RS=-32769", "time_scale=-1", "time_scale=100001", "GV=100001",  "GV=-100001", "GH=100001",
        "GH=-100001", "GF=100001", "GF=-100001",    "G0=100001",         "G0=-100001",
    }) |s| {
        f.head(s).header().open().line(voiced).case(fmt(arena, "set-head-{s}", .{s}), .play, 2);
        f.start().line(voiced).print("# configure {s}\n", .{s}).open().line(voiced)
            .case(fmt(arena, "set-body-{s}", .{s}), .play, 2);
    }

    // ---- frames and magnitudes (4.1) ------------------------------------------------------------
    for ([_][]const u8{
        "UI=-1",       "UI=-2147483648", "F0=19",       "F0=1",        "F0=-1",       "F0=10001",       "F0=2147483647",
        "OQ=101",      "OQ=-1",          "DI=101",      "DI=-1",       "TL=-1",       "TL=-2147483648", "FL=32768",
        "FL=-1",       "AV=100001",      "AV=-100001",  "AH=100001",   "AH=-100001",  "AF=100001",      "AF=-100001",
        "AB=100001",   "AB=-100001",     "A1F=100001",  "A1F=-100001", "A2F=100001",  "A3F=-100001",    "A4F=100001",
        "A5F=-100001", "A6F=100001",     "A7F=-100001", "A8F=100001",  "A8F=-100001", "UI=1948",        "UI=2147483647",
    }) |s| {
        f.start().line(voiced).row(s).case(fmt(arena, "frame-{s}", .{s}), .play, 2);
    }
    f.head("time_scale=100000").header().open().row("UI=1").row("UI=2").case("frame-UI-times-scale", .play, 2);
    f.head("SR=8000 time_scale=100000").header().open().row("UI=2").row("UI=3").case("frame-UI-times-scale-8k", .play, 2);
    f.start().repeat(38, rowText(arena, "UI=1947")).row("UI=504").row("UI=5 FL=1 F0=1000 AV=60 OQ=50")
        .case("frame-flutter-too-late", .play, 2);

    // ---- form: rows -----------------------------------------------------------------------------
    const v61 = fields(voiced, 61);
    const rest = voiced[2..]; // after the first value, 5, and its tab
    f.start().line(v61).case("form-too-few", .play, 2);
    f.start().print("{s}\t7\n", .{voiced}).case("form-too-many", .play, 2);
    f.start().print("{s}\t\t\n", .{voiced}).case("form-two-tabs-at-row-end", .play, 2);
    f.start().print("{s}\t\n", .{v61}).case("form-last-value-empty", .play, 2);
    f.start().print("+5\t{s}\n", .{rest}).case("form-plus-sign", .play, 2);
    f.start().print("0x5\t{s}\n", .{rest}).case("form-hexadecimal", .play, 2);
    f.start().print("5.0\t{s}\n", .{rest}).case("form-decimal-point", .play, 2);
    f.start().print("\t{s}\n", .{rest}).case("form-empty-value", .play, 2);
    f.start().print(" {s}\n", .{voiced}).case("form-space-before", .play, 2);
    f.start().print("{s} \n", .{voiced}).case("form-space-after", .play, 2);
    f.start().line(replace(arena, voiced, "\t", " ")).case("form-spaces-for-tabs", .play, 2);
    f.start().row("UI=5 F1=2147483648").case("form-above-32-bits", .play, 2);
    f.start().row("UI=5 F1=-2147483649").case("form-below-32-bits", .play, 2);
    f.start().row("UI=5 F1=99999999999999999999").case("form-very-long-number", .play, 2);
    f.start().row("UI=5 F1=12a").case("form-not-a-number", .play, 2);
    f.start().row("UI=5 F1=-").case("form-lone-minus", .play, 2);
    f.start().print("0\t0\t55\t{s}\n", .{voiced}).case("form-65-values-under-62-names", .play, 2);
    f.head("").headerLead().open().line(voiced).case("form-62-values-under-65-names", .play, 2);
    f.head("").headerLead().open().print("x\t0\t55\t{s}\n", .{voiced}).case("form-leading-not-a-number", .play, 2);
    f.head("").headerLead().open().print("-1\t0\t55\t{s}\n", .{voiced}).case("form-leading-negative", .play, 2);
    f.head("").headerLead().open().print("\t\t\t{s}\n", .{voiced}).case("form-leading-empty", .play, 2);
    f.head("").headerLead().open().print("7\t9223372036854775807\t3\t{s}\n", .{voiced})
        .case("ok-leading-wrong-unchecked", .play, 0);
    f.head("").headerLead().open().print("7\t0\t9223372036854775808\t{s}\n", .{voiced})
        .case("form-leading-above-63-bits", .play, 2);

    // ---- form: the head and the header row ------------------------------------------------------
    f.head("").line(replaceFirst(arena, hdr, "UI\tF0", "F0\tUI")).open().line(voiced).case("head-names-out-of-order", .play, 2);
    f.head("").print("{s}\t\n", .{hdr}).open().line(voiced).case("head-tab-after-names", .play, 2);
    f.head("").line(replace(arena, hdr, "\t", " ")).open().line(voiced).case("head-names-with-spaces", .play, 2);
    f.head("").line(fields(hdr, 61)).open().line(voiced).case("head-61-names", .play, 2);
    f.head("").print("{s}\tXX\n", .{hdr}).open().line(voiced).case("head-63-names", .play, 2);
    f.head("").raw("frame\toffset\t").header().open().line(voiced).case("head-two-leading-names", .play, 2);
    f.head("").line(" # not a comment").header().open().line(voiced).case("head-space-before-hash", .play, 2);
    f.head("").case("head-no-header-row", .play, 2);
    f.case("head-empty-file", .play, 2);
    f.line("# SR=11025").case("head-one-line", .play, 2);
    for ([_][]const u8{ "SR", "NF", "RS", "GV", "GH", "GF", "G0", "OS", "time_scale", "volume" }) |s| {
        f.raw(without(arena, usual, s)).header().open().line(voiced).case(fmt(arena, "head-without-{s}", .{s}), .play, 2);
    }
    f.head("").line("# NF=4").header().open().line(voiced).case("head-setting-twice", .play, 2);
    f.head("").line("# volume=100").header().open().line(voiced).case("head-volume-twice", .play, 2);
    f.raw(replace(arena, usual, "# SR=", "# SR= ")).header().open().line(voiced).case("head-space-before-value", .play, 2);
    f.raw(replace(arena, usual, "# SR=11025", "# SR =11025")).header().open().line(voiced)
        .case("head-space-before-equals", .play, 2);
    f.raw(replace(arena, usual, "# SR=11025", "# SR=11025 ")).header().open().line(voiced)
        .case("head-space-after-value", .play, 2);
    f.raw(without(arena, replace(arena, usual, "# SR=11025", "# SR=11025 NF=5"), "NF")).header().open().line(voiced)
        .case("head-two-on-a-line", .play, 2);
    f.raw(replace(arena, usual, "# SR=", "# sr=")).header().open().line(voiced).case("head-small-letters", .play, 2);
    f.head("SR=+11025").header().open().line(voiced).case("head-plus-sign", .play, 2);
    f.head("SR=abc").header().open().line(voiced).case("head-not-a-number", .play, 2);
    f.head("SR=").header().open().line(voiced).case("head-no-value", .play, 2);
    f.head("volume=2147483648").header().open().line(voiced).case("head-volume-above-32-bits", .play, 2);
    f.line("# format=another/1").start().line(voiced).case("head-another-format", .play, 2);
    f.head("").print("{s}0\n", .{format}).header().open().line(voiced).case("head-another-version", .play, 2);

    // ---- form: the calls between the rows -------------------------------------------------------
    for ([_][]const u8{
        "# bogus",              "#",                          "# ",                    "#comment",
        "# open ",              "# open now",                 "# close now",           "# create now",
        "# OPEN",               "#open#",                     "# volume = 50",         "# volume=+5",
        "# volume=abc",         "# volume=",                  "# volume=7 ",           "# volume=7 x",
        "# volume=2147483648",  "# volume",                   "# configure NF=4 NF=5", "# configure bogus=3",
        "# configure volume=4", "# configure NF=x",           "# configure NF",        "# configure NF=",
        "# configure NF=+4",    "# configurex",               "# configure=NF",        "# utterance=abc",
        "# utterance= 2",       "# utterance=-2 wave=direct", "# utterance=",          "# utterance=0",
        "# utterance=2foo",     "# utterance=2147483648",     "# utterance",           "# SR=11025",
        format,                 "# clarus=1",
    }) |s| {
        f.start().line(voiced).line("# close").line(s).case(fmt(arena, "call-{s}", .{callName(arena, s)}), .play, 2);
    }

    // ---- --check --------------------------------------------------------------------------------
    f.head("").headerLead().open().print("0\t0\t55\t{s}\n", .{voiced}).print("1\t55\t0\t{s}\n", .{rowText(arena, "UI=0")})
        .print("2\t55\t55\t{s}\n", .{voiced}).line("# close").line("# configure SR=8000 time_scale=250").open()
        .print("3\t110\t100\t{s}\n", .{voiced}).case("check-true", .check, 0);
    f.head("").headerLead().open().print("0\t0\t55\t{s}\n", .{voiced}).print("2\t55\t55\t{s}\n", .{voiced})
        .case("check-wrong-frame", .check, 4);
    f.head("").headerLead().open().print("0\t0\t55\t{s}\n", .{voiced}).print("1\t56\t55\t{s}\n", .{voiced})
        .case("check-wrong-offset", .check, 4);
    f.head("").headerLead().open().print("0\t0\t54\t{s}\n", .{voiced}).case("check-wrong-length", .check, 4);
    f.head("").headerLead().open().print("0\t9223372036854775807\t55\t{s}\n", .{voiced})
        .case("check-offset-of-63-bits", .check, 4);
    f.head("").headerLead().open().print("0\t9223372036854775808\t55\t{s}\n", .{voiced})
        .case("check-offset-above-63-bits", .check, 2);
    f.head("").headerLead().open().print("0000000000000000000000000\t000\t055\t{s}\n", .{voiced})
        .case("check-leading-zeros", .check, 0);
    f.start().line(voiced).case("check-no-columns", .check, 2);
    f.head("").headerLead().open().print("0\t0\t55\t{s}\n", .{voiced}).print("1\t55\t55\t{s}\n", .{rowText(arena, "UI=5 OQ=101")})
        .case("check-refused-row", .check, 2);

    // ---- waves ----------------------------------------------------------------------------------
    f.start().line(voiced).line(silent).case("wave-plain", .wave, 0);
    f.head("volume=1000").header().open().line(voiced).line(voiced).case("wave-beyond-sixteen-bits", .wave, 0);
    f.head("").header().line("# configure SR=8000").open().line(voiced).case("wave-rate-set-before-samples", .wave, 0);
    f.start().line(voiced).line("# configure SR=8000").case("wave-rate-changed-after-samples", .wave, 0);
    f.start().line(voiced).line("# configure SR=8000").open().row("UI=0").case("wave-rate-changed-and-no-sample", .wave, 0);
    f.head("").header().line("# configure SR=8000").case("wave-no-samples", .wave, 0);
    f.start().line(voiced).line("# configure SR=8000").open().line(voiced).case("wave-rate-changed-inside", .wave, 2);
    f.start().line(voiced).line("# utterance=1").line("# configure SR=8000").open().line(voiced)
        .case("wave-rate-changed-inside-first", .split, 2);
    f.head("").header().line("# utterance=1 a").open().line(voiced).line(voiced).line("# close").line("# utterance=2 b")
        .line("# configure SR=8000").open().line(voiced).line("# close").line("# utterance=7").open().line(voiced)
        .line(voiced).line(voiced).line("# close").case("wave-split", .split, 0);
    f.head("").header().line("# utterance=1").line("# utterance=2").open().line(voiced).line("# utterance=3")
        .line("# configure SR=8000").line("# utterance=4").case("wave-split-empty", .split, 0);
    f.start().line(voiced).line("# utterance=1").line(voiced).line("# utterance=2").line(voiced)
        .case("wave-split-samples-before-first", .split, 0);
    f.start().line(voiced).line(voiced).case("wave-split-no-utterance-line", .split, 0);

    return f.cases.items;
}

/// The first `needle` of `text` replaced, as sed's s/// does on a line.
fn replaceFirst(arena: Allocator, text: []const u8, needle: []const u8, with: []const u8) []const u8 {
    const at = std.mem.find(u8, text, needle) orelse return text;
    return std.mem.concat(arena, u8, &.{ text[0..at], with, text[at + needle.len ..] }) catch oom();
}

/// The lines of a head but the one that sets `key`, as grep -v "^# KEY=" leaves them.
fn without(arena: Allocator, text: []const u8, key: []const u8) []const u8 {
    var out: std.ArrayList(u8) = .empty;
    var it = std.mem.splitScalar(u8, std.mem.trimEnd(u8, text, "\n"), '\n');
    while (it.next()) |line| {
        if (std.mem.startsWith(u8, line, "# ") and std.mem.startsWith(u8, line[2..], key) and
            std.mem.startsWith(u8, line[2 + key.len ..], "=")) continue;
        out.print(arena, "{s}\n", .{line}) catch oom();
    }
    return out.items;
}

/// A call's line made part of a case's name: what is not a letter, a digit or '=' becomes '_'.
fn callName(arena: Allocator, call: []const u8) []const u8 {
    const name = arena.dupe(u8, call) catch oom();
    for (name) |*c| {
        if (!std.ascii.isAlphanumeric(c.*) and c.* != '=') c.* = '_';
    }
    return name;
}

fn fmt(arena: Allocator, comptime format: []const u8, args: anytype) []const u8 {
    return std.fmt.allocPrint(arena, format, args) catch oom();
}

fn oom() noreturn {
    @panic("out of memory");
}
