//! t_model BUILD_DIR -- what clarus-datac checks in a model's text form (*.clm), and what it
//! answers when asked about a compiled one.
//!
//! The engine's feature lists depend on the active build, so to keep this test invariant, the
//! models here use standalone schema lists supplied via --schema, paired with the fixture pack
//! tests/vectors/pack/packs/all. Every case creates temporary valid and invalid models under the
//! build directory and checks that invalid models fail with file, line, and clear diagnostics
//! (docs/FORMATS.md):
//!   - all referenced symbols declared (vocabularies, sets, shapes, anchors, records, pools, tables,
//!     feature sets, tracks, inventory phonemes/sounds, language code categories);
//!   - every feature exists with expected kind and vocabulary;
//!   - totality (both branches covered, full sound vocabularies, complete table grids);
//!   - range limits (16-bit record values, non-negative durations, max 8 points per shape, unit
//!     time-form fractions, valid form expressions);
//!   - no unused declarations, plus model check lines;
//!   - measured model '#: output' statistics: entries count match, quarter-entry/context limit,
//!     unseen_exact, and unseen_n floor.
//! Also checks name-based feature binding across schema permutations and --explain output.
//!
//! The script's sed scripts are kept here word for word and run by harness.sed.

const std = @import("std");
const harness = @import("harness");
const sed = harness.sed;
const Io = std.Io;

/// The fixture pack whose files, but for its models, the model that compiles stands among.
const base = "tests/vectors/pack/packs/all";

/// The lists, as schema-a; `main` derives four other states of them.
const schema_a =
    \\# SET NAME int | SET NAME cat VOCABULARY, in the order of the list
    \\local ph cat sound
    \\local next cat sound
    \\local stress cat stress
    \\local dur int
    \\local pos cat pos
    \\local kind cat code
    \\local len int
    \\local prev cat phoneme
    \\pause len int
    \\
;

/// The model that compiles.
const model =
    \\#: clarus-data 1
    \\#: kind model
    \\#: lang zz
    \\#: origin authored
    \\#: source own invention: a model for the tests of the compiler
    \\vocab snd sound \xA4=0 a=1 i=2 t=3 tx=4 n=5
    \\special snd edge=-1
    \\vocab st stress none=0 primary=1 secondary=2
    \\vocab ptype code:p_type statement=1 yes-no=2
    \\vocab phn phoneme a=0 i=1 t=2 n=3 ng=4
    \\uses local ph cat snd
    \\uses local next cat snd
    \\uses local stress cat st
    \\uses local dur int
    \\uses local kind cat ptype
    \\uses local prev cat phn
    \\set vowels snd a i
    \\set stops snd t tx edge
    \\shape flat S
    \\shape rise S A>B@1/3 B-5
    \\pool marks shaped
    \\    rec low flat 100
    \\    rec up rise 100 250 300
    \\end
    \\pool pairs plain snd
    \\    rec ab a i
    \\end
    \\tree lead local ms
    \\    ? ph in vowels
    \\    | ? dur < 50
    \\    | | = 10
    \\    | | = 20
    \\    | ? next in stops
    \\    | | = 30
    \\    | | ? stress is primary
    \\    | | | = 40
    \\    | | | = 50
    \\end
    \\tree F1 local record marks track
    \\    ? ph in vowels
    \\    | = up
    \\    | = low
    \\end
    \\tree pair local record pairs
    \\    = ab
    \\end
    \\table bykind int by local kind
    \\    row statement 7
    \\    row yes-no 9
    \\end
    \\table grid ms by local stress kind
    \\    cols statement yes-no
    \\    row none 1 2
    \\    row primary 3 4
    \\    row secondary 5 6
    \\end
    \\table speed int
    \\    row 0 100
    \\    row 1 80
    \\end
    \\form scale 2
    \\    lookup speed $1
    \\    scale $0 100
    \\end
    \\tree bias local int
    \\    ? prev is ng
    \\    | = 1
    \\    | = 0
    \\end
    \\check lead ph=a dur=49 -> 10 @0
    \\check lead ph=t next=tx -> 30 @2
    \\check lead ph=t next=a stress=primary -> 40 @3
    \\check lead ph=n next=edge -> 30 @2
    \\check F1 ph=i -> up @0
    \\check bykind kind=yes-no -> 9 @1
    \\check grid stress=primary kind=yes-no -> 4 @3
    \\check scale $0=50 $1=1 -> 40
    \\
;

/// A measured model with nothing wrong.
const timing =
    \\#: clarus-data 1
    \\#: kind model
    \\#: lang enus
    \\#: origin measured
    \\#: source measured parameters
    \\#: corpus made up for this test n=9000
    \\#: tool none @ 0
    \\#: output lead class=tree observations=9000 contexts=40 entries=3 unseen_n=1000 unseen_exact=1.000000
    \\#: output base class=constant observations=9000 contexts=1 entries=1 unseen_n=1000 unseen_exact=1.0
    \\#: output grid class=table observations=9000 contexts=100 entries=4 unseen_n=5000 unseen_exact=0.99
    \\#: output rate class=form observations=9000 contexts=50 entries=2 unseen_n=1000 unseen_exact=1 fit_exact=1
    \\#: result fit_exact=1.000000
    \\uses local dur int
    \\uses local len int
    \\tree lead local ms
    \\    ? dur < 50
    \\    | = 10
    \\    | ? dur < 100
    \\    | | = 20
    \\    | | = 30
    \\end
    \\tree base local int
    \\    = 5
    \\end
    \\table grid int by local dur len
    \\    cols 0 1
    \\    row 0 1 2
    \\    row 1 3 4
    \\end
    \\form rate 1
    \\    scale 3 4
    \\    add 1
    \\end
    \\
;

/// What --eval is asked, in numbers, and what it answers, worked out by hand.
const queries =
    \\lead ph=1 dur=49
    \\lead ph=1 dur=50
    \\lead ph=3 next=4
    \\lead ph=3 next=1 stress=1
    \\lead ph=5 next=5 stress=2
    \\F1 ph=2
    \\F1 ph=0
    \\bykind kind=2
    \\grid stress=2 kind=1
    \\scale $0=50 $1=1
    \\
;
const answers = "= 10 @0\n= 20 @1\n= 30 @2\n= 40 @3\n= 50 @4\n= 1 100 250 300 @0\n= 0 100 @1\n" ++
    "= 9 @1\n= 5 @4\n= 40\n";

/// The least tree, two leaves and one test, is what the quarter does not judge over three contexts
/// or more; a tree of more leaves, or two over fewer contexts, is judged as ever.
const least = "/^    | ? dur < 100$/d; /^    | | = 20$/d; s/^    | | = 30$/    | = 30/";

pub fn main(init: std.process.Init) !void {
    var t = try harness.Test.init(init, "t_model");
    var c: Context = .{
        .t = &t,
        .datac = t.program("host/clarus-datac"),
        .p = t.tmpPath("p/tests/vectors/pack/packs/x"),
    };
    try t.makeDir(c.p);

    // ---- the lists, and four other states of them ----------------------------------------------
    try c.writeSchema("schema-a.txt", schema_a);
    try c.writeSchema("schema-added-before.txt", try c.edited(schema_a, "2a local newfeat int"));
    try c.writeSchema("schema-added-after.txt", t.fmt("{s}local extra cat bool\n", .{
        try c.edited(schema_a, "s/^local pos cat pos$/local place cat place/"),
    }));
    // grep -v '^local dur int$'
    try c.writeSchema("schema-removed.txt", try c.edited(schema_a, "/^local dur int$/d"));
    try c.writeSchema("schema-kind.txt", try c.edited(schema_a, "s/^local dur int$/local dur cat stress/"));
    try c.writeSchema("schema-vocab.txt", try c.edited(schema_a, "s/^local stress cat stress$/local stress cat pos/"));
    try c.writeSchema("schema-renamed.txt", try c.edited(schema_a, "s/^local next cat sound$/local following cat sound/"));

    // ---- the model that compiles ---------------------------------------------------------------
    for (try t.filesIn(base, "")) |file| {
        if (std.mem.endsWith(u8, file, ".rules")) continue;
        try t.write(t.fmt("{s}/{s}", .{ c.p, std.fs.path.basename(file) }), try t.read(file));
    }
    try t.write(t.fmt("{s}/m.clm", .{c.p}), model);
    const p_files = try t.filesIn(c.p, "");
    const a_pack = t.tmpPath("a.pack");

    c.cases += 1;
    try c.run(&.{ &.{ "-o", a_pack }, p_files });
    if (c.status != 0) {
        c.t.report("FAIL the model that compiles: refused:", .{});
        c.indented(c.out);
        t.say("t_model: nothing else can be tried", .{});
        std.process.exit(1);
    }

    // ---- every symbol used is declared ---------------------------------------------------------
    try c.bad("a vocabulary that is not declared", at("^uses local ph", "vocabulary 'sounds' is not declared"), "s/^uses local ph cat snd$/uses local ph cat sounds/");
    try c.bad("a set over a vocabulary that is not declared", at("^set vowels", "'set' is followed by a name, a vocabulary declared above"), "s/^set vowels snd/set vowels sndx/");
    try c.bad("a set that is not declared", at("? ph in vowels", "set 'vowelz' is not declared"), onLine("? ph in vowels", "s/vowels/vowelz/"));
    try c.bad("a shape that is not declared", at("rec up", "shape 'risen' is not declared"), "s/rec up rise /rec up risen /");
    try c.bad("an anchor the list lacks", at("^shape rise", "'Q' is not an anchor"), "s/^shape rise S A>B/shape rise S Q>B/");
    try c.bad("a second anchor the list lacks", at("^shape rise", "'BB' is not an anchor"), "s/^shape rise S A>B@/shape rise S A>BB@/");
    try c.bad("a record that is not in the pool", at("| = up", "record 'upp' is not in pool 'marks'"), "s/| = up$/| = upp/");
    try c.bad("a pool that is not declared", at("^tree F1", "pool 'marx' is not declared"), "s/^tree F1 local record marks/tree F1 local record marx/");
    try c.bad("a feature set the engine lacks", at("^tree lead", "'locale' is not a feature set of the engine"), "s/^tree lead local ms/tree lead locale ms/");
    try c.bad("a table that is not declared", at("lookup speed", "'lookup' is followed by a table declared above"), "s/lookup speed /lookup speedy /");
    try c.bad("a track no frame has", at("^tree F1", "'G9' is not a track"), "s/^tree F1 local/tree G9 local/");
    try c.bad("a track's tree named for a position no track drives", "'B6' is not a track", "s/^tree F1 local/tree B6 local/");
    try c.bad("a sound the inventory lacks", at("^vocab snd", "sound 'q' is not declared in the inventory"), "s/ a=1 / q=1 /");
    try c.bad("a phoneme the inventory lacks", at("^vocab phn", "phoneme 'ngx' is not declared in the inventory"), "s/ ng=4$/ ngx=4/");
    try c.bad("a sound numbered otherwise than the inventory numbers it", "sound 'a' is number 1 in the inventory; the model assumes 2: it was fitted against another inventory", "s/ a=1 i=2 / a=2 i=1 /");
    try c.bad("a category the codes lack", at("^vocab ptype", "category 'question' of column 'p_type' is not in the language's codes"), "s/ statement=1 / question=1 /");
    try c.bad("a category numbered otherwise than the codes number it", "category 'statement' of column 'p_type' is 1 in the language's codes; the model assumes 3", "s/ statement=1 / statement=3 /");
    try c.bad("a member that is no symbol of its vocabulary", at("^set vowels", "'ii' is neither a symbol of vocabulary 'snd' nor a number"), "s/^set vowels snd a i$/set vowels snd a ii/");
    try c.bad("a check of an output that is not defined", "'check' is followed by an output defined above", "s/^check lead ph=a /check leed ph=a /");
    try c.bad("a vocabulary the engine lacks", at("^vocab st ", "'stresses' is not a vocabulary of the engine's feature lists"), "s/^vocab st stress /vocab st stresses /");
    try c.bad("a statement that is none", "'frobnicate' does not begin a statement of a model", "$a frobnicate x");
    {
        const dir = try c.copy();
        for ([_][]const u8{ "phones.tsv", "phones-features.tsv", "mouth.tsv" }) |name|
            try Io.Dir.cwd().deleteFile(t.io, t.fmt("{s}/{s}", .{ dir, name }));
        try c.refuse("a vocabulary of sounds with no inventory", "a vocabulary of sounds is held to the inventory, and no file of kind inventory was given", dir);
    }

    // ---- every feature named exists, with the kind and the vocabulary assumed ------------------
    try c.bad("a feature the lists lack", at("^uses local dur", "the model reads feature 'length' of set 'local', which the engine's lists do not have"), "s/^uses local dur int$/uses local length int/");
    try c.bad("a feature of another kind", at("^uses local dur", "feature 'dur' of set 'local' is an integer in the engine's lists; the model assumes a category"), "s/^uses local dur int$/uses local dur cat st/");
    try c.bad("a feature of another vocabulary", at("^uses local stress", "feature 'stress' of set 'local' has the vocabulary 'stress' in the engine's lists; the model assumes 'sound'"), "s/^uses local stress cat st$/uses local stress cat snd/");
    try c.bad("a feature of another set", "the model reads feature 'dur' of set 'pause', which the engine's lists do not have", "s/^uses local dur int$/uses pause dur int/");
    try c.bad("a feature read and not listed", atLine(ln("? dur < 50") - 1, "feature 'dur' of set 'local' is read here and no 'uses' line names it"), "/^uses local dur int$/d");
    try c.bad("a feature listed twice", "feature 'dur' of set 'local' is listed twice", "s/^uses local dur int$/&\\n&/");
    try c.bad("an order test on a category", at("? dur < 50", "feature 'stress' is a category: it is tested with 'in' or 'is', not '<'"), "s/? dur < 50/? stress < 50/");
    try c.bad("a set of one vocabulary tested on a feature of another", "set 'vowels' is over vocabulary 'snd', and feature 'stress' has another", onLine("? ph in vowels", "s/? ph in vowels/? stress in vowels/"));
    try c.bad("a set tested on an integer", "set 'vowels' is over vocabulary 'snd', and feature 'dur' is an integer", onLine("? ph in vowels", "s/? ph in vowels/? dur in vowels/"));

    // ---- totality ------------------------------------------------------------------------------
    try c.bad("a test with one branch", "tree 'lead' is not complete: 1 of its tests has no second branch", "/| | | = 50/d");
    try c.bad("a node written at another depth than its place", at("| | = 20", "the node is written at depth 1 and the order of the tree puts it at depth 2"), "s/    | | = 20$/    | = 20/");
    try c.bad("a node after the tree is complete", atLine(ln("| = low") + 1, "the tree is complete above; this node has no place in it"), "s/    | = low$/&\\n    | = low/");
    try c.bad("a tree of no node", "tree 'pair' is not complete", "/^    = ab$/d");
    try c.bad("a vocabulary of sounds that lacks one", at("^vocab snd", "vocabulary 'snd' has no place for sound 'n' of the inventory"), "s/ n=5$//");
    try c.bad("a vocabulary of phonemes that lacks one", at("^vocab phn", "vocabulary 'phn' has no place for phoneme 'n' of the inventory"), "s/ t=2 n=3 ng=4$/ t=2 ng=4/");
    try c.bad("a table with no row for a member of its key", at("^table bykind", "table 'bykind' has no row for 'yes-no' of vocabulary 'ptype'"), "/^    row yes-no 9$/d");
    try c.bad("a table with no row for a member of its first key", "table 'grid' has no row for 'secondary' of vocabulary 'st'", "/^    row secondary 5 6$/d");
    try c.bad("a table with no column for a member of its second key", "table 'grid' has no column for 'yes-no' of vocabulary 'ptype'", "s/^    cols statement yes-no$/    cols statement/;s/^    row none 1 2$/    row none 1/;s/^    row primary 3 4$/    row primary 3/;s/^    row secondary 5 6$/    row secondary 5/");
    try c.bad("a block with no end", "the block that begins here has no 'end'", "/^tree bias local int$/,/^end$/{/^end$/d}");
    try c.bad("a table with no row", "table 'speed' has no row", "/^    row [01] [0-9]*$/d");
    try c.bad("a form with no step", "form 'scale' has no step", "/^    lookup speed/d;/^    scale \\$0 100$/d");

    // ---- ranges --------------------------------------------------------------------------------
    try c.bad("a record value beyond 16 bits", at("rec up", "value 40000 of record 'up' does not fit in 16 bits"), "s/rec up rise 100 250 300/rec up rise 100 250 40000/");
    try c.bad("a record value below 16 bits", "value -32769 of record 'up' does not fit in 16 bits", "s/rec up rise 100 250 300/rec up rise 100 250 -32769/");
    try c.bad("a negative duration in a leaf", at("| | = 10", "a duration is not negative, and this leaf is -10"), "s/    | | = 10$/    | | = -10/");
    try c.bad("a negative duration in a cell", at("row none 1 2", "a duration is not negative, and this cell is -1"), "s/row none 1 2/row none -1 2/");
    try c.bad("a shape of nine points", at("^shape flat", "shape 'flat' has 9 points; a track writes at most 8 for one segment"), "s/^shape flat S$/shape flat S S S S S S S S S/");
    try c.bad("a record that has not a value for each point", "shape 'flat' has 1 points and the record gives 2 values", "s/rec low flat 100$/rec low flat 100 200/");
    try c.bad("a fraction above one", at("^shape rise", "the way from one anchor to the other is a fraction NUM/DEN"), "s|A>B@1/3|A>B@3/2|");
    try c.bad("a denominator above the limit", "is a fraction NUM/DEN with DEN from 1 to 100", "s|A>B@1/3|A>B@1/101|");
    try c.bad("a denominator of nought", "is a fraction NUM/DEN", "s|A>B@1/3|A>B@1/0|");
    try c.bad("a percentage where a fraction is asked", "is a fraction NUM/DEN", "s|A>B@1/3|A>B@33|");
    try c.bad("a second anchor and no fraction", "a time form that goes towards a second anchor says how far", "s|A>B@1/3|A>B|");
    try c.bad("an offset that is no number", "'-x' is not an offset in milliseconds", "s/ B-5$/ B-x/");
    try c.bad("a form of nine steps", "a form has at most 8 steps", "s/^    scale \\$0 100$/&\\n    add 1\\n    add 1\\n    add 1\\n    add 1\\n    add 1\\n    add 1\\n    add 1/");
    try c.bad("a form of nine inputs", "'form' is followed by a name and the number of its inputs, at most 8", "s/^form scale 2$/form scale 9/");
    try c.bad("an input the form has not", "'$2' is not an operand", "s/^    scale \\$0 100$/    scale $2 100/");
    try c.bad("a division by nought", "'scale' divides by its second operand, and it is 0", "s/^    scale \\$0 100$/    scale $0 0/");
    try c.bad("an empty range", "'clamp' to an empty range: 5 is above 1", "s/^    scale \\$0 100$/&\\n    clamp 5 1/");
    try c.bad("a step that is none", "'divide' is not a step of a form", "s/^    scale \\$0 100$/    divide $0 100/");
    try c.bad("a lookup with a key too many", "table 'speed' has one key", "s/lookup speed \\$1$/lookup speed $1 $0/");
    try c.bad("a row key twice", "row key 'statement' is given twice", "s/^    row yes-no 9$/    row statement 9/");
    try c.bad("a row with a value too few", at("row none 1 2", "a row is its key and 2 values"), "s/row none 1 2/row none 1/");
    try c.bad("rows before the columns are named", "a table with two keys names its columns ('cols') before its rows", "/^    cols statement yes-no$/d");
    try c.bad("a member twice in a set", "'a' is in set 'vowels' already", "s/^set vowels snd a i$/set vowels snd a i a/");
    try c.bad("a number twice in a vocabulary", "vocabulary 'st' already has the symbol 'secondary' or the number 1", "s/ secondary=2$/ secondary=1/");
    try c.bad("an output defined twice", "output 'pair' is defined twice", "s/^tree pair local record pairs$/tree pair local int\\n    = 1\\nend\\n&/");
    try c.bad("a pooled row written twice", "record 'low2' repeats record 'low'", "s/^    rec low flat 100$/&\\n    rec low2 flat 100/;s/^tree pair local record pairs$/tree F2 local record marks track\\n    = low2\\nend\\n&/");
    try c.bad("a model's name that cannot name a section", "cannot name a model", "s/^#: kind model$/#: kind model A_Model/");

    // ---- nothing declared and left unused ------------------------------------------------------
    try c.bad("a feature listed and not read", "feature 'len' is listed and nothing reads it", "s/^uses local dur int$/&\\nuses local len int/");
    try c.bad("a set no tree tests", "set 'spare' is declared and no tree tests it", "s/^set vowels snd a i$/&\\nset spare snd n/");
    try c.bad("a shape no record has", "shape 'extra' is declared and no record has it", "s/^shape flat S$/&\\nshape extra B/");
    try c.bad("a record no leaf names", "record 'spare' is declared and no leaf names it", "s/^    rec low flat 100$/&\\n    rec spare flat 5/");

    // ---- the model's own check lines -----------------------------------------------------------
    try c.bad("a check line with another answer", at("^check lead ph=a", "check: 'lead' answers 10 (entry 0), and the line says 11"), "s/^check lead ph=a dur=49 -> 10 @0$/check lead ph=a dur=49 -> 11 @0/");
    try c.bad("a check line with another entry", "check: 'lead' answers from entry 0, and the line says entry 1", "s/^check lead ph=a dur=49 -> 10 @0$/check lead ph=a dur=49 -> 10 @1/");
    try c.bad("a check line with another record", "check: tree 'F1' does not answer record 'low' here", "s/^check F1 ph=i -> up @0$/check F1 ph=i -> low/");
    try c.bad("a check line with another value of a form", "check: form 'scale' gives 40, and the line says 41", "s/-> 40$/-> 41/");
    try c.bad("a check line where the form has no value", "check: form 'scale' gives no value for these inputs", "s/^check scale \\$0=50 \\$1=1 -> 40$/check scale $0=50 $1=7 -> 40/");
    try c.bad("a check line where the table has no answer", "check: 'bykind' has no answer for these features", "s/^check bykind kind=yes-no -> 9 @1$/check bykind kind=5 -> 9/");
    try c.bad("a check line with a feature the model does not use", "feature 'durr' of set 'local' is not one the model uses", "s/^check lead ph=a dur=49 /check lead ph=a durr=49 /");
    try c.bad("a check line with a value that is none", "'zz' is not a value of feature 'ph'", "s/^check lead ph=a dur=49 /check lead ph=zz dur=49 /");
    try c.bad("a check line of a table no feature keys", "table 'speed' is not keyed by features", "$a check speed -> 100");

    // ---- a measured model says how much of a model it is ---------------------------------------
    const timing_path = t.tmpPath("m/lang/enus/data/timing.clm");
    try t.write(timing_path, timing);
    c.cases += 1;
    try c.run(&.{ &.{"--check"}, &.{timing_path} });
    if (c.status != 0) {
        c.t.report("FAIL a measured model with nothing wrong: refused:", .{});
        c.indented(c.out);
    }
    try c.measured("an output the header does not describe", "timing.clm:29: output 'rate' of a measured model has no '#: output' line", "/^#: output rate /d");
    try c.measured("entries that are not the body's (a tree's leaves)", "timing.clm:8: the header says output 'lead' spends 2 entries, and the model spends 3", "8s/entries=3/entries=2/");
    try c.measured("entries that are not the body's (a table's cells)", "the header says output 'grid' spends 3 entries, and the model spends 4", "10s/entries=4/entries=3/");
    try c.measured("entries that are not the body's (a form's steps)", "the header says output 'rate' spends 1 entries, and the model spends 2", "11s/entries=2/entries=1/");
    try c.measured("a class that is not the body's", "the header says output 'lead' is of class table, and the model defines it as a tree", "8s/class=tree/class=table/");
    try c.measured("a constant that is a tree of three leaves", "the header says output 'lead' is of class constant, and the model defines it as a tree", "8s/class=tree/class=constant/");
    try c.measured("a tree that spends more than a quarter of an entry a context", "timing.clm:8: output lead: 3 entries for 11 distinct contexts is more than a quarter", "8s/contexts=40/contexts=11/");
    try c.measured("a table that spends more than a quarter of an entry a context", "output grid: 4 entries for 15 distinct contexts is more than a quarter", "10s/contexts=100/contexts=15/");
    try c.measuredOk("the least tree (two leaves) over three contexts", least ++ "; 8s/contexts=40/contexts=3/; 8s/entries=3/entries=2/");
    try c.measuredOk("the least tree over fifteen contexts", least ++ "; 8s/contexts=40/contexts=15/; 8s/entries=3/entries=2/");
    try c.measured("two leaves over two contexts", "timing.clm:8: output lead: 2 entries for 2 distinct contexts is more than a quarter", least ++ "; 8s/contexts=40/contexts=2/; 8s/entries=3/entries=2/");
    try c.measured("three leaves over three contexts", "timing.clm:8: output lead: 3 entries for 3 distinct contexts is more than a quarter", "8s/contexts=40/contexts=3/");
    // The second ground (docs/FORMATS.md): a tree over the quarter stands when its header
    // says ground=supportN with N at least 25, and is refused as ever with less, or with no ground.
    try c.measuredOk("a tree over the quarter on the second ground (support25)", "8s/contexts=40/contexts=11/; 8s/$/ ground=support25/");
    try c.measured("a tree over the quarter with support24", "timing.clm:8: output lead: 3 entries for 11 distinct contexts is more than a quarter", "8s/contexts=40/contexts=11/; 8s/$/ ground=support24/");
    try c.measured("a ground not of the form supportN", "timing.clm:8: output lead: ground=lots is not of the form supportN", "8s/$/ ground=lots/");
    try c.measured("a tree of one leaf that says it is a tree, over three contexts", "output base: 1 entries for 3 distinct contexts is more than a quarter", "9s/class=constant/class=tree/; 9s/contexts=1 /contexts=3 /");
    try c.measured("no unseen_exact", "timing.clm:8: output lead: no unseen_exact=", "8s/ unseen_exact=1.000000//");
    try c.measured("unseen_n below the floor of a tree", "timing.clm:8: output lead: unseen_n=999 is below 1000, the least an output of class tree must have been tried on", "8s/unseen_n=1000/unseen_n=999/");
    try c.measured("unseen_n below the floor of a constant", "output base: unseen_n=10 is below 1000, the least an output of class constant", "9s/unseen_n=1000/unseen_n=10/");
    try c.measured("unseen_n below the floor of a table", "output grid: unseen_n=0 is below 1000, the least an output of class table", "10s/unseen_n=5000/unseen_n=0/");
    try c.measured("unseen_n below the floor of a form", "output rate: unseen_n=1 is below 1000, the least an output of class form", "11s/unseen_n=1000/unseen_n=1/");
    try c.measured("no unseen_n at all", "output lead: unseen_n=0 is below 1000", "8s/ unseen_n=1000//");
    try c.measured("more contexts than observations", "output lead: 40 distinct contexts cannot come from 30 observations", "8s/observations=9000/observations=30/");
    try c.measured("an output line for an output the model has not", "timing.clm:12: the header describes an output 'ghost' and the model has none of that name", "11s/.*/&\\n#: output ghost class=tree observations=9 contexts=8 entries=1 unseen_n=1000 unseen_exact=1/");
    try c.measured("an output described twice", "output 'lead' is described twice", "8s/.*/&\\n&/");
    try c.measured("a share above one", "output lead: unseen_exact=1.5 is not a share between 0 and 1", "8s/unseen_exact=1.000000/unseen_exact=1.5/");
    try c.measured("a class that is none", "output lead: class= must be constant, tree, form or table", "8s/class=tree/class=forest/");
    try c.measured("no observations", "output lead: observations=, contexts= and entries= must each be given", "8s/ observations=9000//");
    try c.measured("a word that is no key=value", "output lead: 'exact' is not of the form key=value", "8s/$/ exact/");

    // ---- a tree's depth, written three ways ----------------------------------------------------
    // The nodes of a tree may say how deep they lie by a run of `|` words (as the model above
    // does), by one word `|N`, or not at all (the order of a tree with both branches to every test
    // fixes it): the tree is written in the style its second node is. All three are the same model
    // and the same compiled model.
    const by_number = try restyled(&t, .number);
    const by_none = try restyled(&t, .none);
    try t.write(t.tmpPath("m-number.clm"), by_number);
    try t.write(t.tmpPath("m-none.clm"), by_none);
    try c.run(&.{&.{ "--dump", a_pack, "--as", "model" }});
    c.has("legacy text compiles to ordered rows", "rows lead local ms entries 5");
    const depth_bars = c.out;
    try t.write(t.tmpPath("depth-bars.txt"), depth_bars);
    for ([_]Style{ .number, .none }, [_][]const u8{ by_number, by_none }) |style, text| {
        const dir = try c.copy();
        try t.write(t.fmt("{s}/m.clm", .{dir}), text);
        c.cases += 1;
        const pack = t.tmpPath(t.fmt("d-{t}.pack", .{style}));
        try c.run(&.{ &.{ "-o", pack }, try t.filesIn(dir, "") });
        if (c.status != 0) {
            c.t.report("FAIL the model with its depth written as {t}: refused:", .{style});
            c.indented(c.out);
            continue;
        }
        try c.run(&.{&.{ "--dump", pack, "--as", "model" }});
        try t.write(t.tmpPath(t.fmt("depth-{t}.txt", .{style})), c.out);
        c.cases += 1;
        if (!std.mem.eql(u8, depth_bars, c.out))
            c.t.report("FAIL the model with its depth written as {t} compiles to another model", .{style});
    }
    c.cases += 1;
    if (!(harness.hasLineStarting(by_number, "    |2 ") and std.mem.findScalar(u8, by_none, '|') == null))
        c.t.report("FAIL the restyled models are not written as they should be", .{});
    {
        const dir = try c.copy();
        try t.write(t.fmt("{s}/m.clm", .{dir}), try c.edited(by_number, "s/^    ? ph in vowels$/    |0 ? ph in vowels/"));
        c.cases += 1;
        try c.run(&.{ &.{"--check"}, try t.filesIn(dir, "") });
        if (c.status != 0) {
            c.t.report("FAIL a root written |0: refused:", .{});
            c.indented(c.out);
        }
    }
    try c.badFrom("a number that is not the depth", at("| | = 20", "the node is written at depth 3 and the order of the tree puts it at depth 2"), by_number, "s/^    |2 = 20$/    |3 = 20/");
    try c.badFrom("a number that is not the depth, below it", at("| | = 20", "the node is written at depth 1 and the order of the tree puts it at depth 2"), by_number, "s/^    |2 = 20$/    |1 = 20/");
    try c.badFrom("a root at another depth than nought", at("? ph in vowels", "the node is written at depth 1 and the order of the tree puts it at depth 0"), by_number, "s/^    ? ph in vowels$/    |1 ? ph in vowels/");
    try c.badFrom("a root written with bars", at("? ph in vowels", "the first node of a tree is at depth 0: it is written with no depth, or |0"), by_number, "s/^    ? ph in vowels$/    | ? ph in vowels/");
    try c.badFrom("bars in a tree of numbers", at("| | = 20", "this node gives its depth as bars, and the tree, from its second node on, as a number |N"), by_number, "s/^    |2 = 20$/    | | = 20/");
    try c.badFrom("no depth in a tree of numbers", at("| | = 20", "this node gives its depth as no depth, and the tree, from its second node on, as a number |N"), by_number, "s/^    |2 = 20$/    = 20/");
    try c.badFrom("a number in a tree of bars", at("| | = 20", "this node gives its depth as a number |N, and the tree, from its second node on, as bars"), model, "s/^    | | = 20$/    |2 = 20/");
    try c.badFrom("no depth in a tree of bars", at("| | = 20", "this node gives its depth as no depth, and the tree, from its second node on, as bars"), model, "s/^    | | = 20$/    = 20/");
    try c.badFrom("a depth in a tree written without", at("| | = 20", "this node gives its depth as a number |N, and the tree, from its second node on, as no depth"), by_none, "s/^    = 20$/    |2 = 20/");
    try c.badFrom("bars in a tree written without", at("| | = 20", "this node gives its depth as bars, and the tree, from its second node on, as no depth"), by_none, "s/^    = 20$/    | | = 20/");
    try c.badFrom("a depth with a sign", at("| | = 20", "a depth is written as one word |N"), by_number, "s/^    |2 = 20$/    |-2 = 20/");
    try c.badFrom("a depth that is no number", at("| | = 20", "a depth is written as one word |N"), by_number, "s/^    |2 = 20$/    |two = 20/");
    try c.badFrom("a depth with a leading nought", at("| | = 20", "a depth is written as one word |N"), by_number, "s/^    |2 = 20$/    |02 = 20/");
    try c.badFrom("a depth of ten digits", at("| | = 20", "a depth is written as one word |N"), by_number, "s/^    |2 = 20$/    |1234567890 = 20/");
    try c.badFrom("a depth and bars together", at("| | = 20", "a node is '? FEATURE in SET'"), by_number, "s/^    |2 = 20$/    |2 | = 20/");
    try c.badFrom("a node after the tree, written without depth", atLine(ln("| = low") + 1, "the tree is complete above; this node has no place in it"), by_none, "s/^    = low$/&\\n    = low/");
    try c.badFrom("a test with one branch, written without depth", "tree 'lead' is not complete: 1 of its tests has no second branch", by_none, "/^    = 50$/d");

    // ---- binding by name -----------------------------------------------------------------------
    // The same text compiles wherever its features stand in the lists ...
    try c.run(&.{&.{ "--dump", a_pack, "--as", "model" }});
    try t.write(t.tmpPath("a.txt"), c.out);
    c.has("the model binds dur where the lists have it", "uses local dur at 3 int");
    c.has("the model binds kind where the lists have it", "uses local kind at 5 cat code");
    c.cases += 1;
    const b_pack = t.tmpPath("b.pack");
    const b = try t.run(try c.argv("schema-added-before.txt", &.{ &.{ "-o", b_pack }, p_files }), .{});
    if (b.ok()) {
        try c.runWith("schema-added-before.txt", &.{&.{ "--dump", b_pack, "--as", "model" }}, null);
        c.has("a feature added before it: ph has not moved", "uses local ph at 0 cat sound");
        c.has("a feature added before it: next has moved", "uses local next at 2 cat sound");
        c.has("a feature added before it: dur has moved", "uses local dur at 4 int");
        // ... and gives the same answers there.
        try t.write(t.tmpPath("q.txt"), queries);
        try c.runWith("schema-a.txt", &.{&.{ "--eval", "m", "--pack", a_pack }}, queries);
        const qa = c.out;
        try t.write(t.tmpPath("qa.txt"), qa);
        try c.runWith("schema-added-before.txt", &.{&.{ "--eval", "m", "--pack", b_pack }}, queries);
        const qb = c.out;
        try t.write(t.tmpPath("qb.txt"), qb);
        c.cases += 1;
        try t.write(t.tmpPath("qwant.txt"), answers);
        // Byte for byte, as cmp compares them: answers written with "\r\n" are not these.
        if (!std.mem.eql(u8, qa, answers)) {
            c.t.report("FAIL --eval: not the answers worked out by hand:", .{});
            c.differences(answers, qa);
        }
        c.cases += 1;
        if (!std.mem.eql(u8, qa, qb)) {
            c.t.report("FAIL a feature added before it: the model answers otherwise:", .{});
            c.differences(qa, qb);
        }
    } else {
        c.t.report("FAIL a feature added before it: the model no longer compiles:", .{});
        c.indented(b.stderr);
    }
    // ... and is refused, with the file and the feature named, when one is gone or has changed.
    try c.schemaRefuses("a feature removed", "schema-removed.txt", at("^uses local dur", "the model reads feature 'dur' of set 'local', which the engine's lists do not have"));
    try c.schemaRefuses("a feature renamed", "schema-renamed.txt", at("^uses local next", "the model reads feature 'next' of set 'local', which the engine's lists do not have"));
    try c.schemaRefuses("a feature that changed kind", "schema-kind.txt", at("^uses local dur", "feature 'dur' of set 'local' is a category in the engine's lists; the model assumes an integer"));
    try c.schemaRefuses("a feature that changed vocabulary", "schema-vocab.txt", at("^uses local stress", "feature 'stress' of set 'local' has the vocabulary 'pos' in the engine's lists; the model assumes 'stress'"));

    // A pack compiled by another build is refused only if a feature it reads has moved or changed.
    try c.dumpWith("the lists it was compiled against", "schema-a.txt", 0, "model: binds to the feature lists given");
    try c.dumpWith("a feature added after those it reads, and one it does not read renamed", "schema-added-after.txt", 0, "model: binds to the feature lists given");
    try c.dumpWith("a feature it reads has moved", "schema-added-before.txt", 1, "model: reads feature 'next' at position 1 of set 'local', where the lists have 'newfeat'");
    try c.dumpWith("a feature it reads has another name, and nothing else has changed", "schema-renamed.txt", 1, "model: reads feature 'next' at position 1 of set 'local', where the lists have 'following'");
    try c.dumpWith("a feature it reads is gone", "schema-removed.txt", 1, "model: does not bind to the feature lists given");
    try c.dumpWith("a feature it reads changed kind", "schema-kind.txt", 1, "model: feature 'dur' of set 'local' has changed its kind or its vocabulary");
    try c.dumpWith("a feature it reads changed vocabulary", "schema-vocab.txt", 1, "model: feature 'stress' of set 'local' has changed its kind or its vocabulary");
    c.cases += 1;
    try c.runWith("schema-added-before.txt", &.{&.{ "--eval", "m", "--pack", a_pack }}, queries);
    if (c.status != 1) c.t.report("FAIL a pack whose features have moved was evaluated (status {?d})", .{c.status});
    c.has("a pack whose features have moved is not evaluated", "the model does not bind to the feature lists in force");

    const audit = try t.run(&.{ c.datac, "--audit-rules", a_pack }, .{});
    c.out = audit.stderr;
    c.status = audit.status;
    if (c.status != 1) c.t.report("FAIL accepted an imported tree in a release pack", .{});
    c.has("the audit rejects legacy input even after conversion", "model/m/lead still uses a tree");

    // ---- --explain names the entry -------------------------------------------------------------
    // From the text: in the symbols of the model, with the lines of the file.
    const m_clm = t.fmt("{s}/m.clm", .{c.p});
    try c.run(&.{ &.{ "--explain", "m/lead" }, p_files, &.{ "ph=t", "next=a", "stress=primary" } });
    if (c.status != 0) c.t.report("FAIL --explain from the text: status {?d}", .{c.status});
    c.has("--explain names the value, the entry and its line", t.fmt("model/m lead: 40  (entry 3 of 5; {s}:{d})", .{ m_clm, ln("| | | = 40") }));
    c.has("--explain names the first test and how it went", t.fmt("m.clm:{d}  ? ph in set 0  (ph = 3: no)", .{ln("? ph in vowels")}));
    c.has("--explain names the last test and how it went", t.fmt("m.clm:{d}  ? stress is 1  (stress = 1: yes)", .{ln("? stress is primary")}));
    c.has("--explain ends at the leaf", t.fmt("m.clm:{d}  = 40", .{ln("| | | = 40")}));
    try c.run(&.{ &.{ "--explain", "m/lead" }, p_files, &.{ "ph=a", "dur=50" } });
    c.has("--explain, another way through the tree", t.fmt("model/m lead: 20  (entry 1 of 5; {s}:{d})", .{ m_clm, ln("| | = 20") }));
    c.has("--explain names an integer test", "? dur < 50  (dur = 50: no)");
    try c.run(&.{ &.{ "--explain", "m/F1" }, p_files, &.{"ph=i"} });
    c.has("--explain names a record and its entry", t.fmt("model/m F1: record 1 100 250 300  (entry 0 of 2; {s}:{d})", .{ m_clm, ln("| = up") }));
    try c.run(&.{ &.{ "--explain", "m/grid" }, p_files, &.{ "stress=primary", "kind=yes-no" } });
    c.has("--explain names a table's cell", t.fmt("model/m grid: 4  (entry 3 of 6: row 1, column 1; {s}:{d})", .{ m_clm, ln("row primary 3 4") }));
    try c.run(&.{ &.{ "--explain", "m/scale" }, p_files, &.{ "$0=50", "$1=1" } });
    c.has("--explain gives a form's value", "model/m scale: 40  (a form of 2 steps)");
    // From a pack: in numbers, with no lines to name.
    try c.run(&.{&.{ "--explain", "m/lead", "--pack", a_pack, "ph=3", "next=1", "stress=1" }});
    if (c.status != 0) c.t.report("FAIL --explain from a pack: status {?d}", .{c.status});
    c.has("--explain from a pack names the entry", "model/m lead: 40  (entry 3 of 5)");
    c.has("--explain from a pack names the nodes", "node 6  ? stress is 1  (stress = 1: yes)");
    try c.run(&.{&.{ "--explain", "m/bykind", "--pack", a_pack, "kind=7" }});
    if (c.status != 1) c.t.report("FAIL --explain of a key the table lacks: status {?d}", .{c.status});
    c.has("--explain says when there is no value", "model/m bykind: no value (CLARUS_E_DATA)");
    try c.run(&.{&.{ "--explain", "m/nope", "--pack", a_pack }});
    if (c.status != 1) c.t.report("FAIL --explain of an output that is not there: status {?d}", .{c.status});
    c.has("--explain lists the outputs there are", "has no output 'nope'; it has: lead F1 pair bykind grid speed scale bias");
    try c.run(&.{&.{ "--explain", "m/lead", "--pack", a_pack, "bogus=1" }});
    c.has("--explain refuses a feature the model does not read", "the model reads no feature 'bogus' for this output");
    try c.run(&.{&.{ "--explain", "m/lead", "--pack", a_pack, "ph=a" }});
    c.has("--explain of a pack knows no symbols", "'a' is not a value of feature 'ph'");
    try c.run(&.{&.{ "--explain", "m/lead", "--pack", a_pack, "--symbols", "ph=a" }});
    c.has("--symbols uses the pack inventory", "model/m lead: 10  (entry 0 of 5)");
    try c.run(&.{&.{ "--explain", "other/lead", "--pack", a_pack }});
    c.has("--explain of a model the pack lacks", "the pack has no section 'model/other'");

    t.finish("t_model: {d} cases", .{c.cases});
}

/// What the script keeps in its shell variables: the cases counted, the copies made, and the
/// output and status of the last run of clarus-datac.
const Context = struct {
    t: *harness.Test,
    datac: []const u8,
    /// The directory of the model that compiles, in a fixture pack's place.
    p: []const u8,
    cases: usize = 0,
    copies: usize = 0,
    /// Standard output, then standard error, of the last run (the script's `2>&1`).
    out: []const u8 = "",
    status: ?u8 = null,

    fn writeSchema(c: *Context, name: []const u8, text: []const u8) !void {
        try c.t.write(c.t.tmpPath(name), text);
    }

    /// clarus-datac, the lists of SCHEMA (a file of the test's directory), and `parts` in order.
    fn argv(c: *Context, schema: []const u8, parts: []const []const []const u8) ![]const []const u8 {
        var list: std.ArrayList([]const u8) = .empty;
        try list.appendSlice(c.t.arena, &.{ c.datac, "--schema", c.t.tmpPath(schema) });
        for (parts) |part| try list.appendSlice(c.t.arena, part);
        return list.items;
    }

    /// Runs clarus-datac with the lists of SCHEMA; its output is in `out`, its status in `status`.
    fn runWith(c: *Context, schema: []const u8, parts: []const []const []const u8, stdin: ?[]const u8) !void {
        const r = try c.t.run(try c.argv(schema, parts), .{ .stdin = stdin });
        c.out = c.t.fmt("{s}{s}", .{ r.stdout, r.stderr });
        c.status = r.status;
    }

    /// Runs clarus-datac with the lists of schema-a.
    fn run(c: *Context, parts: []const []const []const u8) !void {
        try c.runWith("schema-a.txt", parts, null);
    }

    /// A fresh copy of the model that compiles and its files; returns its directory.
    fn copy(c: *Context) ![]const u8 {
        const t = c.t;
        c.copies += 1;
        const dir = t.tmpPath(t.fmt("c{d}/tests/vectors/pack/packs/x", .{c.copies}));
        try t.makeDir(dir);
        for (try t.filesIn(c.p, "")) |file|
            try t.write(t.fmt("{s}/{s}", .{ dir, std.fs.path.basename(file) }), try t.read(file));
        return dir;
    }

    /// The files of DIR are refused with a message that holds FRAGMENT.
    fn refuse(c: *Context, what: []const u8, fragment: []const u8, dir: []const u8) !void {
        c.cases += 1;
        try c.run(&.{ &.{"--check"}, try c.t.filesIn(dir, "") });
        if (c.status != 1) {
            c.t.report("FAIL {s}: exit status {?d} where a refusal (1) was expected", .{ what, c.status });
            c.indented(c.out);
            return;
        }
        if (std.mem.find(u8, c.out, fragment) == null) {
            c.t.report("FAIL {s}: refused, but not for the reason expected ('{s}'):", .{ what, fragment });
            c.indented(c.out);
        }
    }

    /// TEXT edited by the sed script SCRIPT.
    fn edited(c: *Context, text: []const u8, script: []const u8) ![]const u8 {
        return sed.run(c.t.arena, text, script, .{});
    }

    /// The model that compiles, edited by SCRIPT, is refused for FRAGMENT.
    fn bad(c: *Context, what: []const u8, fragment: []const u8, script: []const u8) !void {
        try c.badFrom(what, fragment, model, script);
    }

    /// SOURCE, edited by SCRIPT, in place of the model that compiles, is refused for FRAGMENT.
    fn badFrom(c: *Context, what: []const u8, fragment: []const u8, source: []const u8, script: []const u8) !void {
        const dir = try c.copy();
        try c.t.write(c.t.fmt("{s}/m.clm", .{dir}), try c.edited(source, script));
        try c.refuse(what, fragment, dir);
    }

    /// The measured model, edited by SCRIPT, alone in a directory of its own.
    fn measuredCopy(c: *Context, script: []const u8) ![]const u8 {
        const t = c.t;
        c.copies += 1;
        const dir = t.tmpPath(t.fmt("c{d}/lang/enus/data", .{c.copies}));
        try t.write(t.fmt("{s}/timing.clm", .{dir}), try c.edited(timing, script));
        return dir;
    }

    /// The measured model, edited by SCRIPT, is refused for FRAGMENT.
    fn measured(c: *Context, what: []const u8, fragment: []const u8, script: []const u8) !void {
        try c.refuse(what, fragment, try c.measuredCopy(script));
    }

    /// The measured model, edited by SCRIPT, compiles.
    fn measuredOk(c: *Context, what: []const u8, script: []const u8) !void {
        const dir = try c.measuredCopy(script);
        c.cases += 1;
        try c.run(&.{ &.{"--check"}, try c.t.filesIn(dir, "") });
        if (c.status != 0) {
            c.t.report("FAIL {s}: refused:", .{what});
            c.indented(c.out);
        }
    }

    /// The output of the last run holds FRAGMENT.
    fn has(c: *Context, what: []const u8, fragment: []const u8) void {
        c.cases += 1;
        if (std.mem.find(u8, c.out, fragment) == null) {
            c.t.report("FAIL {s}: '{s}' is not in:", .{ what, fragment });
            c.indented(c.out);
        }
    }

    /// The model that compiles is refused for FRAGMENT under the lists of SCHEMA.
    fn schemaRefuses(c: *Context, what: []const u8, schema: []const u8, fragment: []const u8) !void {
        c.cases += 1;
        try c.runWith(schema, &.{ &.{"--check"}, try c.t.filesIn(c.p, "") }, null);
        if (c.status != 1)
            c.t.report("FAIL {s}: exit status {?d} where a refusal (1) was expected", .{ what, c.status });
        if (std.mem.find(u8, c.out, fragment) == null) {
            c.t.report("FAIL {s}: not refused for '{s}':", .{ what, fragment });
            c.indented(c.out);
        }
    }

    /// --dump of the pack of the model that compiles, under the lists of SCHEMA, exits with
    /// STATUS and says FRAGMENT.
    fn dumpWith(c: *Context, what: []const u8, schema: []const u8, status: u8, fragment: []const u8) !void {
        c.cases += 1;
        try c.runWith(schema, &.{&.{ "--dump", c.t.tmpPath("a.pack") }}, null);
        if (c.status != status) {
            c.t.report("FAIL {s}: exit status {?d}, expected {d}", .{ what, c.status, status });
            c.indented(c.out);
        }
        if (std.mem.find(u8, c.out, fragment) == null) {
            c.t.report("FAIL {s}: '{s}' is not in:", .{ what, fragment });
            c.indented(c.out);
        }
    }

    /// Prints each line of TEXT indented by four spaces (the script's `sed 's/^/    /'`).
    fn indented(c: *Context, text: []const u8) void {
        var it = harness.lines(text);
        while (it.next()) |line| c.t.say("    {s}", .{line});
    }

    /// Prints the lines in which WANT and GOT differ, `<` for WANT's and `>` for GOT's, written
    /// as Zig strings so that a line end of "\r\n" shows (the script prints diff's).
    fn differences(c: *Context, want: []const u8, got: []const u8) void {
        var w = harness.lines(want);
        var g = harness.lines(got);
        var number: usize = 0;
        while (true) {
            number += 1;
            const x = w.next();
            const y = g.next();
            if (x == null and y == null) break;
            if (x != null and y != null and std.mem.eql(u8, x.?, y.?)) continue;
            if (x) |line| c.t.say("    {d}< \"{f}\"", .{ number, std.zig.fmtString(line) });
            if (y) |line| c.t.say("    {d}> \"{f}\"", .{ number, std.zig.fmtString(line) });
        }
    }
};

/// The fragment of a refusal that names the line of the model that compiles on which PATTERN
/// first stands, "m.clm:N: REST".
fn at(comptime pattern: []const u8, comptime rest: []const u8) []const u8 {
    return atLine(ln(pattern), rest);
}

fn atLine(comptime number: usize, comptime rest: []const u8) []const u8 {
    return std.fmt.comptimePrint("m.clm:{d}: {s}", .{ number, rest });
}

/// The line of the model that compiles on which PATTERN, a basic RE, first stands (the
/// script's `ln`, a grep).
fn ln(comptime pattern: []const u8) usize {
    return comptime number: {
        @setEvalBranchQuota(1_000_000);
        const re: sed.Regex = .{ .pattern = pattern };
        var it = harness.lines(model);
        var number: usize = 0;
        while (it.next()) |line| {
            number += 1;
            if (re.find(line) != null) break :number number;
        }
        @compileError("the model has no line '" ++ pattern ++ "'");
    };
}

/// The sed script `"$(ln PATTERN)COMMAND"`: COMMAND on the line on which PATTERN first stands.
fn onLine(comptime pattern: []const u8, comptime command: []const u8) []const u8 {
    return comptime std.fmt.comptimePrint("{d}{s}", .{ ln(pattern), command });
}

const Style = enum { number, none };

/// The model that compiles, its trees' nodes written so, line for line (the script's `restyle`,
/// an awk program): a node `    | | = 20` becomes `    |2 = 20`, or `    = 20`.
fn restyled(t: *harness.Test, style: Style) ![]const u8 {
    var out: std.ArrayList(u8) = .empty;
    var it = harness.lines(model);
    while (it.next()) |line| {
        if (node(line)) |n| {
            try out.appendSlice(t.arena, "    ");
            if (style == .number and n.depth > 0) try out.print(t.arena, "|{d} ", .{n.depth});
            try out.appendSlice(t.arena, n.rest);
        } else try out.appendSlice(t.arena, line);
        try out.append(t.arena, '\n');
    }
    return out.items;
}

/// A line of a tree, `^    (\| )*[?=] `: its bars counted, and what follows them.
fn node(line: []const u8) ?struct { depth: usize, rest: []const u8 } {
    if (!std.mem.startsWith(u8, line, "    ")) return null;
    var rest = line[4..];
    var depth: usize = 0;
    while (std.mem.startsWith(u8, rest, "| ")) : (depth += 1) rest = rest[2..];
    if (rest.len < 2 or (rest[0] != '?' and rest[0] != '=') or rest[1] != ' ') return null;
    return .{ .depth = depth, .rest = rest };
}
