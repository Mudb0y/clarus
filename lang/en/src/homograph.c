/*
 * lang/en/src/homograph.c -- unified English homograph disambiguation using the phrase-level
 * Viterbi POS tagger (pos.h) plus targeted domain collocations for same-POS heteronyms.
 *
 * Contracts:
 *  - pos.h: `en_homograph_resolve`, `en_homograph_resolve_words` (replaces ad-hoc heuristics)
 *  - phrase.h: `en_homograph` (retained for backward compatibility until word.c switches over)
 *
 * Rules follow standard English grammar and phonetics (quirk-1985 chs. 3, 5, 9, 13, 16, app. I;
 * roach-2009 ch. 12). Pure C11, bounded integer arithmetic, < 8 KiB stack frames.
 */
#include <string.h>

#include "pos.h"
#include "text/lex.h"

enum {
    HG_MAX_READ = 8,
    HG_WIN      = 64,
    HG_KEY_MAX  = 64
};

/* ---- small string and sorted-table helpers -------------------------------------------------- */

static bool is(const uint8_t *s, size_t n, const char *w)
{
    return strlen(w) == n && memcmp(s, w, n) == 0;
}

static bool ends_with(const uint8_t *s, size_t n, const char *suf)
{
    size_t k = strlen(suf);

    return n >= k && memcmp(s + n - k, suf, k) == 0;
}

static bool in_list(const uint8_t *s, size_t n, const char *const *list)
{
    for (size_t i = 0; list[i] != NULL; i++)
        if (is(s, n, list[i]))
            return true;
    return false;
}

static int cmp_key(const uint8_t *k, size_t m, const char *w)
{
    size_t n = strlen(w);
    size_t l = m < n ? m : n;
    int c = memcmp(k, w, l);

    return c != 0 ? c : (m > n) - (m < n);
}

static int find_sorted(const uint8_t *k, size_t m, const char *const *tbl, size_t n)
{
    size_t lo = 0, hi = n;

    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        int c = cmp_key(k, m, tbl[mid]);

        if (c == 0) return (int)mid;
        if (c < 0) hi = mid;
        else lo = mid + 1;
    }
    return -1;
}

#define IN_TBL(k, m, tbl) (find_sorted((k), (m), (tbl), sizeof(tbl) / sizeof((tbl)[0])) >= 0)

/* ---- heteronym word inventories (strictly ASCII-sorted) ------------------------------------- */

static const char *const seg_names[] = {
    "agape", "axes", "bass", "bow", "dove", "drawer", "gallant", "lead", "live",
    "moped", "number", "pasty", "primer", "putting", "read", "recreate", "resign",
    "row", "sewer", "slough", "sow", "supply", "tear", "wind", "wound"
};

enum {
    SEG_AGAPE = 0, SEG_AXES, SEG_BASS, SEG_BOW, SEG_DOVE, SEG_DRAWER, SEG_GALLANT,
    SEG_LEAD, SEG_LIVE, SEG_MOPED, SEG_NUMBER, SEG_PASTY, SEG_PRIMER, SEG_PUTTING,
    SEG_READ, SEG_RECREATE, SEG_RESIGN, SEG_ROW, SEG_SEWER, SEG_SLOUGH, SEG_SOW,
    SEG_SUPPLY, SEG_TEAR, SEG_WIND, SEG_WOUND
};

/* Standard noun/adj (initial stress) vs. verb (non-initial stress) stress-shift pairs. */
static const char *const stress_shift_words[] = {
    "accent", "address", "ally", "annex", "attribute", "combat", "combine", "commune",
    "compact", "compound", "compress", "concert", "conduct", "confine", "conflict",
    "conscript", "console", "consort", "construct", "contest", "contract", "contrast",
    "converse", "convert", "convict", "decrease", "defect", "desert", "detail", "dictate",
    "digest", "discharge", "discount", "entrance", "escort", "exploit", "export", "extract",
    "ferment", "finance", "frequent", "impact", "import", "incense", "incline", "increase",
    "insert", "insult", "mismatch", "object", "outlaw", "overflow", "overlap", "overtake",
    "perfect", "perfume", "permit", "present", "proceed", "produce", "progress", "project",
    "protest", "purport", "rampage", "rebate", "rebel", "recall", "recess", "record",
    "recount", "redress", "refill", "refund", "refuse", "regress", "reject", "relay",
    "reprint", "reroute", "research", "resume", "retail", "rewrite", "segment", "subject",
    "sublet", "surcharge", "survey", "suspect", "torment", "transfer", "transport",
    "undercut", "underwrite", "update", "upgrade"
};

/* Noun (initial stress) vs. adjective/verb (non-initial stress) shift pairs. */
static const char *const adj_shift_words[] = {
    "complex", "content", "contents", "invalid", "minute", "upset"
};

/* -ate noun/adj (unstressed reduced -xt/-Xt) vs. verb (stressed -et) pairs. */
static const char *const ate_words[] = {
    "advocate", "agglomerate", "alternate", "animate", "appropriate", "approximate",
    "articulate", "associate", "certificate", "confederate", "conglomerate", "consummate",
    "coordinate", "degenerate", "delegate", "deliberate", "desiccate", "desolate",
    "duplicate", "elaborate", "estimate", "graduate", "intimate", "laminate", "moderate",
    "precipitate", "predicate", "separate", "subordinate", "syndicate", "triplicate"
};

/* -ed words alternating between 2-syllable adjective (-Xd) and 1-syllable past/participle verb. */
static const char *const ed_adj_words[] = {
    "aged", "beloved", "blessed", "crooked", "cursed", "dogged", "learned", "legged"
};

/* Voice-alternating noun/adj (voiceless s/T) vs. verb (voiced z/D) heteronyms (quirk-1985 app. I).
   Guarding match_voice with this list prevents hijacking non-homograph multi-variant words such as
   `with`, `yeas`, `chartreuse`, `scythe`, `warehouses`, `versus`, and `anglos`. */
static const char *const voice_shift_words[] = {
    "abuse", "close", "diffuse", "excuse", "grease", "house", "misuse", "mouth",
    "reuse", "sheath", "use", "wreath"
};

/* ---- phonological reading matchers ---------------------------------------------------------- */

static int load_readings(const clarus_langdata *d, const uint8_t *k, size_t m, en_wp *r, int maxr)
{
    clarus_buf b = CLARUS_BUF_INIT;
    int nv = clarus_lex_lookup(d, k, m, 0, &b, NULL);
    int nr = 0;

    for (int i = 0; i < nv && nr < maxr; i++) {
        b.len = 0;
        if (clarus_lex_lookup(d, k, m, i, &b, NULL) > 0 && en_wp_parse(&r[nr], b.p, b.len) == 0)
            nr++;
    }
    clarus_buf_free(&b);
    return nr;
}

static int count_syllables(const en_wp *w)
{
    int ns = 0;

    for (int j = 0; j < w->n; j++)
        if (en_is_nucleus(w->ph[j]))
            ns++;
    return ns;
}

static int find_ph_reading(const en_wp *r, int nr, uint8_t ph)
{
    for (int i = 0; i < nr; i++)
        for (int j = 0; j < r[i].n; j++)
            if (r[i].ph[j] == ph && r[i].st[j] == 1)
                return i;
    for (int i = 0; i < nr; i++)
        for (int j = 0; j < r[i].n; j++)
            if (r[i].ph[j] == ph)
                return i;
    return -1;
}

static bool wp_has_ph(const en_wp *w, uint8_t ph)
{
    for (int j = 0; j < w->n; j++)
        if (w->ph[j] == ph)
            return true;
    return false;
}

/* Append regular English plural/3sg -s ending to `*w` (quirk-1985 app. I). */
static bool wp_add_s(en_wp *w)
{
    const char *suf = "z";
    uint8_t c = w->n > 0 ? w->ph[w->n - 1] : 0;
    size_t k;

    if (c != 0 && strchr("szSZCJ", c) != NULL)
        suf = "Xz";
    else if (c != 0 && strchr("ptkfT", c) != NULL)
        suf = "s";
    k = strlen(suf);
    if (w->n + (int)k > EN_W_MAX)
        return false;
    for (size_t i = 0; i < k; i++) {
        uint8_t p = (uint8_t)suf[i];
        w->ph[w->n] = p;
        w->st[w->n] = en_is_nucleus(p) ? 0 : EN_W_CONS;
        w->syl[w->n] = 0;
        w->part[w->n] = 0;
        w->join[w->n] = 0;
        w->n++;
    }
    return true;
}

static bool strip_s_base(const uint8_t *k, size_t m, bool try_es, size_t *bm)
{
    if (m <= 3 || k[m - 1] != 's')
        return false;
    if (try_es) {
        size_t x = m - 2;
        if (x >= 3 && k[m - 2] == 'e' &&
            (k[x - 1] == 's' || k[x - 1] == 'x' || k[x - 1] == 'z' ||
             (x >= 2 && k[x - 1] == 'h' && (k[x - 2] == 'c' || k[x - 2] == 's')))) {
            *bm = x;
            return true;
        }
        return false;
    }
    if (k[m - 2] == 's')
        return false;
    *bm = m - 1;
    return true;
}

/* Match voice-alternating pairs: final s/z or T/D, and plural -sXz/-zXz (quirk-1985 app. I). */
static void match_voice(const en_wp *r, int nr, int *voiceless, int *voiced)
{
    static const uint8_t pairs[2][2] = { { 's', 'z' }, { 'T', 'D' } };

    for (int p = 0; p < 2 && *voiceless < 0; p++)
        for (int i = 0; i < nr && *voiceless < 0; i++)
            for (int j = 0; j < nr && *voiceless < 0; j++)
                if (r[i].n == r[j].n && r[i].n > 1 &&
                    r[i].ph[r[i].n - 1] == pairs[p][0] && r[j].ph[r[j].n - 1] == pairs[p][1] &&
                    memcmp(r[i].ph, r[j].ph, (size_t)r[i].n - 1) == 0)
                    *voiceless = i, *voiced = j;
    if (*voiceless < 0) {
        for (int pass = 0; pass < 2 && *voiceless < 0; pass++) {
            uint8_t pref = pass == 0 ? 'X' : 'x';
            for (int i = 0; i < nr && *voiceless < 0; i++)
                for (int j = 0; j < nr && *voiceless < 0; j++)
                    if (r[i].n == r[j].n && r[i].n >= 4 &&
                        r[i].ph[r[i].n - 1] == 'z' && r[j].ph[r[j].n - 1] == 'z' &&
                        r[i].ph[r[i].n - 2] == pref && r[j].ph[r[j].n - 2] == pref &&
                        r[i].ph[r[i].n - 3] == 's' && r[j].ph[r[j].n - 3] == 'z' &&
                        memcmp(r[i].ph, r[j].ph, (size_t)r[i].n - 3) == 0)
                        *voiceless = i, *voiced = j;
        }
    }
}

/* Match initial-stress (syl0) vs. non-initial-stress (syl_non0) across 2- and 3+-syllable words
   (covers e.g. record, attribute, overflow, recreate, resume, complex, invalid, minute). */
static void match_stress_shift(const en_wp *r, int nr, int *syl0, int *syl_non0)
{
    for (int i = 0; i < nr; i++) {
        int n0 = -1;
        bool has_later_nuc = false;
        bool later_prim = false;

        for (int j = 0; j < r[i].n; j++) {
            if (!en_is_nucleus(r[i].ph[j]))
                continue;
            if (n0 < 0) {
                n0 = j;
            } else {
                has_later_nuc = true;
                if (r[i].st[j] == 1)
                    later_prim = true;
            }
        }
        if (n0 < 0 || !has_later_nuc)
            continue;
        if (*syl0 < 0 && r[i].st[n0] == 1)
            *syl0 = i;
        if (*syl_non0 < 0 && r[i].st[n0] != 1 && later_prim)
            *syl_non0 = i;
    }
}

/* Match -ate noun/adj (unstressed x/X) vs. verb (stressed e). */
static void match_ate(const en_wp *r, int nr, int *reduced, int *full)
{
    for (int i = 0; i < nr; i++) {
        int last = -1;

        for (int j = 0; j < r[i].n; j++)
            if (en_is_nucleus(r[i].ph[j]))
                last = j;
        if (last < 0)
            continue;
        if (*reduced < 0 && r[i].st[last] == 0 && (r[i].ph[last] == 'x' || r[i].ph[last] == 'X'))
            *reduced = i;
        if (*full < 0 && (r[i].st[last] == 2 || r[i].st[last] == 1) && r[i].ph[last] == 'e')
            *full = i;
    }
}

/* Match -ed 1-syllable verb vs. 2-syllable adjective (or 2-syl vs. 3-syl for `beloved`). */
static void match_ed_syl(const en_wp *r, int nr, int *shorter, int *longer)
{
    int min_s = 99, max_s = 0;

    for (int i = 0; i < nr; i++) {
        int ns = count_syllables(&r[i]);
        if (ns < min_s) { min_s = ns; *shorter = i; }
        if (ns > max_s) { max_s = ns; *longer = i; }
    }
    if (min_s >= max_s)
        *shorter = *longer = -1;
}

/* ---- phrase-window collocation helpers (same-POS heteronyms only) --------------------------- */

/* Clause-local collocation bounds around `target`: stops at phrase breaks and subordinating
   conjunctions/relatives so cues from another clause do not bleed across ("A tear formed as
   she began to tear the letter"). */
static void clause_bounds(const en_pos_word *w, const uint8_t *tags, uint32_t nw, uint32_t target,
                          uint32_t *p0, uint32_t *p1)
{
    uint32_t a = target, b = target + 1;

    while (a > 0 && w[a].pbreak == 0 && tags[a - 1] != EN_POS_REL_SUB)
        a--;
    while (b < nw && w[b].pbreak == 0 && tags[b] != EN_POS_REL_SUB)
        b++;
    *p0 = a;
    *p1 = b;
}

static bool phrase_has_cue(const en_pos_word *w, uint32_t p0, uint32_t p1, uint32_t skip,
                           const char *const *tbl, size_t ntbl)
{
    for (uint32_t j = p0; j < p1; j++) {
        if (j == skip)
            continue;
        if (find_sorted(w[j].s, w[j].n, tbl, ntbl) >= 0)
            return true;
    }
    return false;
}

#define PHRASE_HAS(w, p0, p1, skip, tbl) \
    phrase_has_cue((w), (p0), (p1), (skip), (tbl), sizeof(tbl) / sizeof((tbl)[0]))

/* ---- segmental heteronym disambiguation ----------------------------------------------------- */

static int pick_segmental(int id, bool is_pl, bool is_bowed, const en_pos_word *w, uint32_t nw,
                          uint32_t target, const uint8_t *tags, const en_wp *r, int nr)
{
    /* Domain cue tables (all strictly ASCII-sorted). */
    static const char *const bass_fish[] = {
        "black", "catch", "catching", "caught", "dinner", "eat", "eating", "fillet",
        "fish", "fishing", "freshwater", "fried", "grilled", "hook", "hooked", "lake",
        "largemouth", "ocean", "pond", "reel", "river", "roasted", "salmon", "sea",
        "smallmouth", "stream", "striped", "trout"
    };
    static const char *const bass_music[] = {
        "acoustic", "amp", "amplifier", "audio", "band", "baritone", "beat", "boost",
        "chord", "chords", "clef", "deep", "double", "drum", "drummer", "drums",
        "electric", "fret", "fretless", "guitar", "guitarist", "heavy", "instrument",
        "jazz", "low", "melody", "music", "musical", "note", "notes", "octave",
        "orchestra", "play", "played", "player", "playing", "plays", "pop", "punk",
        "rhythm", "rock", "singer", "singing", "solo", "song", "sound", "speaker",
        "speakers", "string", "strings", "subwoofer", "synth", "tenor", "tone", "tones",
        "treble", "tune", "upright", "vocal", "voice", "voices", "volume", "woofer"
    };
    static const char *const lead_role[] = {
        "actor", "actress", "article", "cast", "character", "commanding", "design",
        "detective", "dog", "early", "engineering", "extend", "follow", "followed",
        "game", "goal", "goals", "guitarist", "held", "hold", "holding", "keep",
        "kept", "leash", "lose", "lost", "margin", "narrow", "paragraph", "part",
        "point", "points", "police", "position", "project", "promising", "puppy",
        "race", "regain", "role", "sales", "score", "singer", "singers", "slim",
        "story", "take", "taken", "taking", "team", "tech", "time", "vocalist", "vocals"
    };
    static const char *const lead_metal[] = {
        "acid", "alloy", "alloys", "apron", "aprons", "arsenic", "ballast", "balloon",
        "balloons", "batteries", "battery", "boots", "bullet", "bullets", "cadmium",
        "chemical", "chemicals", "contain", "contained", "containing", "contains",
        "contaminated", "contamination", "copper", "crystal", "dust", "element",
        "exposure", "flashing", "foil", "free", "fumes", "gas", "gasoline", "glass",
        "glaze", "heavy", "ingot", "ingots", "iron", "leach", "leaching", "level",
        "levels", "lined", "lining", "mercury", "metal", "metallic", "metals", "mine",
        "mining", "molten", "ore", "ores", "oxide", "paint", "painted", "paints",
        "pencil", "pencils", "pewter", "pipe", "pipes", "piping", "plate", "plates",
        "plumbing", "poison", "poisoned", "poisoning", "pure", "radiation", "roof",
        "roofing", "scrap", "sheet", "sheeting", "shield", "shielded", "shielding",
        "shot", "sinker", "sinkers", "smelt", "smelting", "soil", "solder", "solid",
        "stained", "steel", "strip", "tank", "tin", "toxic", "trace", "traces",
        "weight", "weighted", "weights", "wire", "zinc"
    };
    static const char *const bow_ribbon_music[] = {
        "archer", "archery", "arrow", "arrows", "blue", "box", "cello", "crossbow",
        "dress", "fiddle", "gift", "green", "hair", "hat", "horsehair", "knot", "lace",
        "laces", "longbow", "neck", "package", "pink", "present", "pretty", "purple",
        "quiver", "rainbow", "red", "ribbon", "rosin", "satin", "shoe", "shoes", "shoot",
        "shot", "silk", "string", "strings", "tie", "tied", "velvet", "viola", "violin",
        "wear", "wearing", "white", "wore", "worn", "yellow"
    };
    static const char *const bow_nautical[] = {
        "across", "boat", "canoe", "captain", "deck", "ferry", "hull", "kayak", "keel",
        "maritime", "nautical", "prow", "sailor", "ship", "starboard", "stern", "vessel",
        "yacht"
    };
    static const char *const bow_gesture_adj[] = {
        "courtly", "curtain", "deep", "dramatic", "final", "formal", "graceful", "humble",
        "low", "polite", "respectful", "solemn", "stiff", "theatrical"
    };
    static const char *const bow_gesture_verb[] = {
        "gave", "give", "given", "made", "make", "offer", "offered", "perform",
        "performed", "take", "taken", "took"
    };
    static const char *const tear_rip[] = {
        "bag", "banner", "bill", "book", "cable", "canvas", "carpet", "cartilage",
        "check", "cloth", "coat", "contract", "cover", "cuff", "curtain", "document",
        "dress", "envelope", "fabric", "flag", "foil", "hem", "hole", "hose", "jacket",
        "jeans", "leather", "letter", "ligament", "map", "mend", "meniscus", "mesh",
        "muscle", "net", "note", "page", "painting", "pants", "paper", "patch", "photo",
        "pipe", "plastic", "pocket", "poster", "receipt", "rip", "roof", "rotator",
        "rug", "sail", "screen", "seam", "sew", "sheet", "shirt", "sleeve", "stitch",
        "tape", "tendon", "tent", "ticket", "tire", "tissue", "vinyl", "wall",
        "wallpaper", "wear", "wrap", "zipper"
    };
    static const char *const tear_eye[] = {
        "cheek", "cheeks", "cried", "cry", "crying", "drop", "drops", "duct", "eye",
        "eyes", "gas", "grief", "joy", "rolled", "sad", "shed", "sob", "sobbed",
        "streamed", "trickled", "weep", "welled", "wept", "wipe", "wiped"
    };
    static const char *const row_bad[] = {
        "angry", "bitter", "blazing", "domestic", "family", "fierce", "furious", "heated",
        "huge", "loud", "major", "massive", "nasty", "noisy", "public", "shouting",
        "terrible", "ugly", "violent"
    };
    static const char *const row_verbs[] = {
        "cause", "caused", "had", "have", "having", "made", "make", "pick", "picked",
        "sparked", "start", "started"
    };
    static const char *const row_line_prev[] = {
        "back", "bottom", "first", "front", "last", "long", "neat", "next", "second",
        "single", "straight", "third", "top"
    };
    static const char *const sewer_tailor[] = {
        "cloth", "clothes", "clothing", "cotton", "craft", "dress", "dressmaker",
        "embroidery", "fabric", "garment", "hem", "linen", "machine", "needle", "patch",
        "pattern", "quilt", "quilts", "seam", "seamstress", "sew", "sewing", "shirt",
        "silk", "skilled", "stitch", "stitching", "tailor", "textile", "thread", "wool",
        "yarn"
    };
    static const char *const axes_math[] = {
        "cartesian", "chart", "coordinate", "coordinates", "earth", "graph", "horizontal",
        "major", "minor", "origin", "orthogonal", "perpendicular", "plane", "plot",
        "principal", "rotate", "rotation", "spin", "symmetry", "three", "two", "vertical",
        "x", "y", "z"
    };
    static const char *const primer_book[] = {
        "basic", "beginner", "beginners", "book", "chapter", "child", "children",
        "elementary", "english", "guide", "handy", "history", "introduction",
        "introductory", "latin", "published", "quick", "read", "reading", "school",
        "short", "student", "students", "study", "textbook", "wrote"
    };
    static const char *const drawer_artist[] = {
        "artist", "bill", "bills", "cartoon", "cartoons", "check", "checks", "comic",
        "draft", "pencil", "portrait", "portraits", "sketch", "skilled", "talented"
    };
    static const char *const number_numb[] = {
        "arm", "cold", "feet", "finger", "fingers", "freezing", "frost", "hand", "hands",
        "leg", "lips", "pain", "shock", "toe", "toes"
    };
    static const char *const pasty_pie[] = {
        "ate", "bake", "baked", "bakery", "beef", "cornish", "crust", "dinner", "eat",
        "eating", "hot", "lunch", "meat", "oven", "pastry", "pie", "potato", "warm"
    };
    static const char *const putting_golf[] = {
        "ball", "birdie", "bogey", "club", "course", "golf", "green", "greens", "hole",
        "match", "par", "practice", "practiced", "putter", "shot", "stroke", "tournament"
    };
    static const char *const resign_again[] = {
        "again", "agent", "agreement", "another", "contract", "deal", "extension", "free",
        "lease", "player", "roster", "season", "team", "year", "years"
    };
    static const char *const slough_marsh[] = {
        "bayou", "creek", "deep", "despond", "duck", "marsh", "mud", "pond", "river",
        "swamp", "valley", "water", "wetland"
    };
    static const char *const agape_love[] = {
        "biblical", "charity", "christian", "divine", "eros", "feast", "greek", "love",
        "philia", "theology", "unconditional"
    };
    static const char *const gallant_court[] = {
        "attention", "attentions", "bow", "gentleman", "ladies", "manner", "manners",
        "toward", "towards", "woman", "women"
    };
    uint8_t tag = tags[target];
    uint32_t p0 = 0, p1 = nw;
    bool has_prev, has_next;
    const uint8_t *pk = NULL, *nk = NULL;
    size_t np = 0, nn = 0;

    clause_bounds(w, tags, nw, target, &p0, &p1);
    has_prev = target > p0;
    has_next = target + 1 < p1;
    if (has_prev) { pk = w[target - 1].s; np = w[target - 1].n; }
    if (has_next) { nk = w[target + 1].s; nn = w[target + 1].n; }

    switch (id) {
    case SEG_READ:
        if (is_pl)
            return find_ph_reading(r, nr, 'i');
        if (tag == EN_POS_VERB_PAST || tag == EN_POS_VERB_PART)
            return find_ph_reading(r, nr, 'E');
        return find_ph_reading(r, nr, 'i');

    case SEG_LIVE:
        if (en_pos_is_main_verb(tag))
            return find_ph_reading(r, nr, 'I');
        return find_ph_reading(r, nr, 'Y');

    case SEG_WIND:
        if (en_pos_is_main_verb(tag) || (has_next && (is(nk, nn, "up") || is(nk, nn, "down"))))
            return find_ph_reading(r, nr, 'Y');
        return find_ph_reading(r, nr, 'I');

    case SEG_WOUND:
        if (is_pl)
            return find_ph_reading(r, nr, 'u');
        if (tag == EN_POS_VERB_PAST || tag == EN_POS_VERB_PART)
            return find_ph_reading(r, nr, 'W');
        if (has_next && (is(nk, nn, "up") || is(nk, nn, "down")) &&
            (!has_prev || tags[target - 1] != EN_POS_DET))
            return find_ph_reading(r, nr, 'W');
        return find_ph_reading(r, nr, 'u');

    case SEG_DOVE:
        if (is_pl)
            return find_ph_reading(r, nr, 'H');
        if (tag == EN_POS_VERB_PAST)
            return find_ph_reading(r, nr, 'o');
        return find_ph_reading(r, nr, 'H');

    case SEG_SOW:
        if (en_pos_is_main_verb(tag))
            return find_ph_reading(r, nr, 'o');
        return find_ph_reading(r, nr, 'W');

    case SEG_TEAR:
        if (en_pos_is_main_verb(tag))
            return find_ph_reading(r, nr, 'E');
        if (!PHRASE_HAS(w, p0, p1, target, tear_eye)) {
            if (PHRASE_HAS(w, p0, p1, target, tear_rip))
                return find_ph_reading(r, nr, 'E');
            /* "tear in <NP>" (where NP is not eye/eyes) is a rip/damage. */
            if (has_next && is(nk, nn, "in"))
                return find_ph_reading(r, nr, 'E');
        }
        return find_ph_reading(r, nr, 'I');

    case SEG_BOW:
        if (is_bowed) {
            static const char *const bowed_o[] = {
                "arch", "cello", "fiddle", "leg", "legs", "string", "strings", "violin", "window"
            };
            if (PHRASE_HAS(w, p0, p1, target, bowed_o))
                return find_ph_reading(r, nr, 'o');
            return find_ph_reading(r, nr, 'W');
        }
        if (en_pos_is_main_verb(tag))
            return find_ph_reading(r, nr, 'W');
        if (PHRASE_HAS(w, p0, p1, target, bow_ribbon_music))
            return find_ph_reading(r, nr, 'o');
        if (PHRASE_HAS(w, p0, p1, target, bow_nautical))
            return find_ph_reading(r, nr, 'W');
        if (has_prev && IN_TBL(pk, np, bow_gesture_adj))
            return find_ph_reading(r, nr, 'W');
        for (uint32_t j = target > p0 + 4 ? target - 4 : p0; j < target; j++)
            if (IN_TBL(w[j].s, w[j].n, bow_gesture_verb) && !(has_next && is(nk, nn, "tie")))
                return find_ph_reading(r, nr, 'W');
        return find_ph_reading(r, nr, 'o');

    case SEG_LEAD:
        if (is_pl || en_pos_is_main_verb(tag))
            return find_ph_reading(r, nr, 'i');
        if (has_next && IN_TBL(nk, nn, lead_role))
            return find_ph_reading(r, nr, 'i');
        if (PHRASE_HAS(w, p0, p1, target, lead_metal))
            return find_ph_reading(r, nr, 'E');
        if (PHRASE_HAS(w, p0, p1, target, lead_role))
            return find_ph_reading(r, nr, 'i');
        if (has_prev && (is(pk, np, "of") || is(pk, np, "from") || is(pk, np, "with")) && !has_next)
            return find_ph_reading(r, nr, 'E');
        return find_ph_reading(r, nr, 'i');

    case SEG_BASS:
        if ((has_prev && IN_TBL(pk, np, bass_fish)) || (has_next && IN_TBL(nk, nn, bass_fish)))
            return find_ph_reading(r, nr, 'A');
        if (PHRASE_HAS(w, p0, p1, target, bass_music))
            return find_ph_reading(r, nr, 'e');
        return find_ph_reading(r, nr, 'A');

    case SEG_ROW:
        if (en_pos_is_main_verb(tag))
            return find_ph_reading(r, nr, 'o');
        if ((has_next && is(nk, nn, "of")) || (has_prev && IN_TBL(pk, np, row_line_prev)))
            return find_ph_reading(r, nr, 'o');
        if (has_prev && IN_TBL(pk, np, row_bad))
            return find_ph_reading(r, nr, 'W');
        for (uint32_t j = target > p0 + 3 ? target - 3 : p0; j < target; j++)
            if (IN_TBL(w[j].s, w[j].n, row_verbs) && target >= p0 + 2 &&
                (is(w[target - 1].s, w[target - 1].n, "a") ||
                 (target >= p0 + 3 && is(w[target - 2].s, w[target - 2].n, "a"))))
                return find_ph_reading(r, nr, 'W');
        return find_ph_reading(r, nr, 'o');

    case SEG_SEWER:
        if (PHRASE_HAS(w, p0, p1, target, sewer_tailor))
            return find_ph_reading(r, nr, 'o');
        return find_ph_reading(r, nr, 'u');

    case SEG_AXES:
        if (PHRASE_HAS(w, p0, p1, target, axes_math))
            return find_ph_reading(r, nr, 'i');
        return find_ph_reading(r, nr, 'I') >= 0 ? find_ph_reading(r, nr, 'I')
                                                : find_ph_reading(r, nr, 'X');

    case SEG_PRIMER:
        if (PHRASE_HAS(w, p0, p1, target, primer_book))
            return find_ph_reading(r, nr, 'I');
        return find_ph_reading(r, nr, 'Y');

    case SEG_DRAWER: {
        int s1 = -1, s2 = -1;
        match_ed_syl(r, nr, &s1, &s2);
        if (s1 < 0 || s2 < 0)
            return -1;
        return PHRASE_HAS(w, p0, p1, target, drawer_artist) ? s2 : s1;
    }

    case SEG_NUMBER: {
        int with_b = -1, no_b = -1;
        for (int i = 0; i < nr; i++) {
            if (wp_has_ph(&r[i], 'b') && with_b < 0) with_b = i;
            if (!wp_has_ph(&r[i], 'b') && no_b < 0) no_b = i;
        }
        if (with_b < 0 || no_b < 0)
            return -1;
        if (tag == EN_POS_ADJ && (!has_prev || tags[target - 1] != EN_POS_DET) &&
            PHRASE_HAS(w, p0, p1, target, number_numb))
            return no_b;
        return with_b;
    }

    case SEG_PASTY:
        if (PHRASE_HAS(w, p0, p1, target, pasty_pie))
            return find_ph_reading(r, nr, 'A');
        return find_ph_reading(r, nr, 'e');

    case SEG_PUTTING:
        if (PHRASE_HAS(w, p0, p1, target, putting_golf))
            return find_ph_reading(r, nr, 'H');
        return find_ph_reading(r, nr, 'U');

    case SEG_RECREATE: {
        int s0 = -1, sn = -1;
        match_stress_shift(r, nr, &s0, &sn);
        if (s0 < 0 || sn < 0)
            return -1;
        /* Transitive "recreate the scene" -> re-create (sn); intransitive "recreate in..." -> s0. */
        if (has_next && (tags[target + 1] == EN_POS_DET || tags[target + 1] == EN_POS_PRON_OBJ ||
                         en_pos_is_noun(tags[target + 1]) || tags[target + 1] == EN_POS_ADJ))
            return sn;
        return s0;
    }

    case SEG_RESIGN: {
        int rs = -1, rz = -1;
        for (int i = 0; i < nr; i++) {
            if (wp_has_ph(&r[i], 's') && rs < 0) rs = i;
            if (wp_has_ph(&r[i], 'z') && rz < 0) rz = i;
        }
        if (rs < 0 || rz < 0)
            return -1;
        return PHRASE_HAS(w, p0, p1, target, resign_again) ? rs : rz;
    }

    case SEG_SLOUGH:
        if (!en_pos_is_main_verb(tag) && PHRASE_HAS(w, p0, p1, target, slough_marsh))
            return find_ph_reading(r, nr, 'W');
        return find_ph_reading(r, nr, 'H');

    case SEG_SUPPLY:
        if (tag == EN_POS_ADV)
            return find_ph_reading(r, nr, 'H');
        return find_ph_reading(r, nr, 'Y');

    case SEG_AGAPE: {
        int s2 = -1, s3 = -1;
        match_ed_syl(r, nr, &s2, &s3);
        if (s2 < 0 || s3 < 0)
            return -1;
        return PHRASE_HAS(w, p0, p1, target, agape_love) ? s3 : s2;
    }

    case SEG_MOPED: {
        int s1 = -1, s2 = -1;
        match_ed_syl(r, nr, &s1, &s2);
        if (s1 < 0 || s2 < 0)
            return -1;
        return (tag == EN_POS_VERB_PAST || tag == EN_POS_VERB_PART) ? s1 : s2;
    }

    case SEG_GALLANT: {
        int s0 = -1, sn = -1;
        match_stress_shift(r, nr, &s0, &sn);
        if (s0 < 0 || sn < 0)
            return -1;
        return PHRASE_HAS(w, p0, p1, target, gallant_court) ? sn : s0;
    }

    default:
        return -1;
    }
}

/* ---- unified homograph resolver (pos.h) ----------------------------------------------------- */

static bool is_voice_shift(const uint8_t *k, size_t m)
{
    return IN_TBL(k, m, voice_shift_words) ||
           (m > 3 && k[m - 1] == 's' && k[m - 2] != 's' && IN_TBL(k, m - 1, voice_shift_words));
}

static bool is_known_homograph_base(const uint8_t *k, size_t m)
{
    return IN_TBL(k, m, stress_shift_words) || IN_TBL(k, m, adj_shift_words) ||
           IN_TBL(k, m, ate_words) || IN_TBL(k, m, seg_names) || IN_TBL(k, m, ed_adj_words) ||
           IN_TBL(k, m, voice_shift_words);
}

int en_homograph_resolve_words(const clarus_langdata *d, const en_pos_word *words, uint32_t nw,
                               uint32_t target, en_wp *w)
{
    static const char *const min_nums[] = {
        "any", "each", "eight", "every", "five", "four", "last", "next", "nine", "one",
        "per", "second", "seven", "six", "ten", "that", "third", "this", "three", "two"
    };
    static const char *const min_nouns[] = {
        "ago", "before", "break", "call", "count", "drive", "hand", "later", "limit",
        "mark", "notice", "pause", "ride", "silence", "time", "timer", "wait", "walk", "warning"
    };
    en_wp r[HG_MAX_READ];
    uint8_t tags[HG_WIN];
    const en_pos_word *win_w = words;
    uint32_t win_n = nw, win_t = target;
    const uint8_t *k;
    size_t m, sm;
    int nr, seg_id = -1;
    bool from_base = false, is_pl = false, is_bowed = false;
    uint8_t tag;

    if (d == NULL || words == NULL || w == NULL || target >= nw || words[target].n == 0)
        return 0;
    k = words[target].s;
    m = words[target].n;
    sm = m;

    /* Fast path: check if target (or its stripped -s/-es base) has 2+ lexicon readings. */
    nr = load_readings(d, k, m, r, HG_MAX_READ);
    if (nr < 2) {
        for (int pass = 0; pass < 2 && nr < 2; pass++) {
            size_t bm = 0;
            int bnr;

            if (!strip_s_base(k, m, pass == 0, &bm))
                continue;
            bnr = load_readings(d, k, bm, r, HG_MAX_READ);
            if (bnr < 2)
                continue;
            if (is_known_homograph_base(k, bm)) {
                nr = bnr;
                sm = bm;
                from_base = true;
                is_pl = true;
                break;
            }
        }
        if (nr < 2)
            return 0;
    }

    /* Slice a bounded window of at most HG_WIN words centered on `target`. */
    if (nw > HG_WIN) {
        uint32_t half = HG_WIN / 2;
        uint32_t start = target > half ? target - half : 0;
        if (start + HG_WIN > nw)
            start = nw - HG_WIN;
        win_w = words + start;
        win_n = HG_WIN;
        win_t = target - start;
    }
    if (en_pos_tag_words(d, win_w, win_n, tags) != 0)
        return 0;
    tag = tags[win_t];

    /* 1. Polish / polish (capitalization + imperative verb; falls back to GB LOT '@' vowel). */
    if (is(k, m, "polish")) {
        int pick;
        if (!win_w[win_t].cap || tag == EN_POS_VERB_BASE) {
            pick = find_ph_reading(r, nr, 'a');
            if (pick < 0)
                pick = find_ph_reading(r, nr, '@');
        } else {
            pick = find_ph_reading(r, nr, 'o');
        }
        if (pick < 0)
            return 0;
        *w = r[pick];
        return 1;
    }

    /* 2. Closed segmental heteronym families (including -s plurals, bowed, re-/mis-). */
    if (is(k, m, "bowed")) {
        seg_id = SEG_BOW;
        is_bowed = true;
    } else {
        seg_id = find_sorted(k, sm, seg_names, sizeof seg_names / sizeof seg_names[0]);
        if (seg_id < 0 && !from_base && m > 3 && k[m - 1] == 's' && k[m - 2] != 's') {
            seg_id = find_sorted(k, m - 1, seg_names, sizeof seg_names / sizeof seg_names[0]);
            if (seg_id >= 0) {
                sm = m - 1;
                is_pl = true;
            }
        }
        if (seg_id < 0 && !from_base && m > 4 && k[m - 1] == 's' && k[m - 2] == 'e') {
            size_t bm = 0;
            if (strip_s_base(k, m, true, &bm)) {
                seg_id = find_sorted(k, bm, seg_names, sizeof seg_names / sizeof seg_names[0]);
                if (seg_id >= 0) {
                    sm = bm;
                    is_pl = true;
                }
            }
        }
        if (seg_id < 0 && !from_base && m >= 5 && memcmp(k, "re", 2) == 0) {
            int sub = find_sorted(k + 2, m - 2, seg_names, sizeof seg_names / sizeof seg_names[0]);
            if (sub == SEG_READ || sub == SEG_WIND || sub == SEG_WOUND)
                seg_id = sub;
        }
        if (seg_id < 0 && !from_base && m >= 6 && memcmp(k, "mis", 3) == 0) {
            int sub = find_sorted(k + 3, m - 3, seg_names, sizeof seg_names / sizeof seg_names[0]);
            if (sub == SEG_READ || sub == SEG_LEAD)
                seg_id = sub;
        }
    }
    if (seg_id >= 0) {
        int pick = pick_segmental(seg_id, is_pl, is_bowed, win_w, win_n, win_t, tags, r, nr);
        if (pick < 0)
            return 0;
        *w = r[pick];
        if (from_base && !wp_add_s(w))
            return 0;
        return 1;
    }

    /* 3. -ed adjective (2-syl) vs. past/participle verb (1-syl). */
    if (!from_base && IN_TBL(k, m, ed_adj_words)) {
        int v_rd = -1, a_rd = -1;
        match_ed_syl(r, nr, &v_rd, &a_rd);
        if (v_rd >= 0 && a_rd >= 0) {
            bool is_adj = (tag == EN_POS_ADJ);
            /* "aged six" / "aged forty" takes 1-syllable /eJd/. */
            if (is(k, m, "aged") && win_t + 1 < win_n && win_w[win_t + 1].pbreak == 0 &&
                tags[win_t + 1] == EN_POS_NUM)
                is_adj = false;
            *w = r[is_adj ? a_rd : v_rd];
            return 1;
        }
    }

    /* 4. Voice-alternating pairs (s/z, T/D, -sXz/-zXz), strictly whitelisted to real heteronyms. */
    if (is_voice_shift(k, sm)) {
        int vl = -1, vd = -1;
        match_voice(r, nr, &vl, &vd);
        if (vl >= 0 && vd >= 0) {
            bool as_verb = en_pos_is_main_verb(tag);
            *w = r[as_verb ? vd : vl];
            if (from_base && !wp_add_s(w))
                return 0;
            return 1;
        }
    }

    /* 5. Noun (syl0) vs. Adjective/Verb (syl_non0): complex, content, contents, invalid, minute, upset. */
    if (IN_TBL(k, sm, adj_shift_words)) {
        int s0 = -1, sn = -1;
        match_stress_shift(r, nr, &s0, &sn);
        if (s0 >= 0 && sn >= 0) {
            bool use_sn;
            if (is(k, m, "contents")) {
                use_sn = en_pos_is_main_verb(tag);
            } else if (is(k, m, "minute")) {
                bool force_noun = (win_t > 0 && win_w[win_t].pbreak == 0 &&
                                   IN_TBL(win_w[win_t - 1].s, win_w[win_t - 1].n, min_nums)) ||
                                  (win_t + 1 < win_n && win_w[win_t + 1].pbreak == 0 &&
                                   IN_TBL(win_w[win_t + 1].s, win_w[win_t + 1].n, min_nouns));
                use_sn = !force_noun && tag == EN_POS_ADJ;
            } else {
                use_sn = (tag == EN_POS_ADJ || en_pos_is_main_verb(tag));
            }
            *w = r[use_sn ? sn : s0];
            if (from_base && !wp_add_s(w))
                return 0;
            return 1;
        }
    }

    /* 6. Standard Noun/Adj (syl0) vs. Verb (syl_non0) stress-shift pairs (+ -s/-es inflections). */
    {
        size_t bm = sm;
        bool in_ss = IN_TBL(k, bm, stress_shift_words);

        if (!in_ss && !from_base && bm > 3 && k[bm - 1] == 's') {
            if (k[bm - 2] != 's' && IN_TBL(k, bm - 1, stress_shift_words))
                in_ss = true;
            else if (k[bm - 2] == 'e' && strip_s_base(k, bm, true, &bm) &&
                     IN_TBL(k, bm, stress_shift_words))
                in_ss = true;
        }
        if (in_ss) {
            int s0 = -1, sn = -1;
            match_stress_shift(r, nr, &s0, &sn);
            if (s0 >= 0 && sn >= 0) {
                bool as_verb = en_pos_is_main_verb(tag);
                *w = r[as_verb ? sn : s0];
                if (from_base && !wp_add_s(w))
                    return 0;
                return 1;
            }
        }
    }

    /* 7. -ate Noun/Adj (reduced -xt/-Xt) vs. Verb (full -et), including -ates inflections. */
    {
        size_t bm = sm;
        bool in_ate = IN_TBL(k, bm, ate_words) ||
                      (!from_base && bm > 3 && k[bm - 1] == 's' && k[bm - 2] != 's' &&
                       IN_TBL(k, bm - 1, ate_words));
        if (in_ate) {
            int red = -1, ful = -1;
            match_ate(r, nr, &red, &ful);
            if (red >= 0 && ful >= 0) {
                bool as_verb = en_pos_is_main_verb(tag);
                *w = r[as_verb ? ful : red];
                if (from_base && !wp_add_s(w))
                    return 0;
                return 1;
            }
        }
    }

    return 0;
}

static size_t extract_key_lower(const uint8_t *s, size_t n, uint8_t *out)
{
    size_t m = 0;

    for (size_t i = 0; i < n && m < HG_KEY_MAX; i++) {
        uint8_t c = s[i];
        if (c >= 'A' && c <= 'Z')
            c = (uint8_t)(c - 'A' + 'a');
        if ((c >= 'a' && c <= 'z') || c == '\'')
            out[m++] = c;
    }
    return m;
}

int en_homograph_resolve(const clarus_front *fe, const clarus_stretch *u, uint32_t word,
                         const uint8_t *k, size_t m, bool cap, en_wp *w)
{
    const clarus_langdata *d;
    en_pos_word words[HG_WIN];
    uint8_t keys[HG_WIN][HG_KEY_MAX];
    uint32_t start = 0, end, nw = 0, target = 0;
    uint8_t carry_pbrk = 0;
    bool have_target = false;

    if (fe == NULL || u == NULL || k == NULL || m == 0 || w == NULL || word >= u->nword)
        return 0;
    if ((u->word[word].flags & CLARUS_W_LETTER) != 0)
        return 0;
    d = clarus_front_data(fe);
    if (d == NULL)
        return 0;

    /* Fast-reject words that cannot possibly be homographs before extracting the stretch window. */
    {
        clarus_buf b = CLARUS_BUF_INIT;
        int nv = clarus_lex_lookup(d, k, m, 0, &b, NULL);
        clarus_buf_free(&b);
        if (nv < 2) {
            size_t bm = 0;
            bool maybe = false;
            for (int pass = 0; pass < 2 && !maybe; pass++) {
                if (strip_s_base(k, m, pass == 0, &bm)) {
                    clarus_buf b2 = CLARUS_BUF_INIT;
                    int bnv = clarus_lex_lookup(d, k, bm, 0, &b2, NULL);
                    clarus_buf_free(&b2);
                    if (bnv >= 2)
                        maybe = true;
                }
            }
            if (!maybe)
                return 0;
        }
    }

    /* Extract up to HG_WIN words around `word`, preserving cross-phrase comma breaks for
       discourse cues (", then dove into the wind"). */
    if (u->nword > HG_WIN) {
        uint32_t half = HG_WIN / 2;
        start = word > half ? word - half : 0;
        if (start + HG_WIN > u->nword)
            start = u->nword - HG_WIN;
        end = start + HG_WIN;
    } else {
        end = u->nword;
    }

    for (uint32_t i = start; i < end && nw < HG_WIN; i++) {
        const uint8_t *ws = NULL;
        size_t wn = 0, km = 0;
        bool wcap = false;
        uint8_t pbrk = (i > start && u->word[i].phrase != u->word[i - 1].phrase) ? 1 : 0;

        if (i == word) {
            km = m < HG_KEY_MAX ? m : HG_KEY_MAX;
            memcpy(keys[nw], k, km);
            wcap = cap;
        } else if (clarus_front_word_text(fe, i, &ws, &wn, &wcap) == 0 && ws != NULL) {
            km = extract_key_lower(ws, wn, keys[nw]);
        }

        /* Skip hyphenated "re-" prefix emitted as a separate word before a verb/noun,
           carrying any phrase break across it ("Wait, re-record the track."). */
        if (i != word && km == 2 && memcmp(keys[nw], "re", 2) == 0 &&
            i + 1 < end && u->word[i + 1].phrase == u->word[i].phrase) {
            carry_pbrk |= pbrk;
            continue;
        }

        words[nw].s = keys[nw];
        words[nw].n = (uint32_t)km;
        words[nw].cap = (uint8_t)(wcap ? 1 : 0);
        words[nw].letter = (uint8_t)((u->word[i].flags & CLARUS_W_LETTER) != 0);
        words[nw].pbreak = (uint8_t)(pbrk | carry_pbrk);
        words[nw].qmark = (uint8_t)(strchr((const char *)u->word[end - 1].after, '?') != NULL);
        carry_pbrk = 0;
        if (i == word) {
            target = nw;
            have_target = true;
        }
        nw++;
    }
    if (!have_target)
        return 0;
    return en_homograph_resolve_words(d, words, nw, target, w);
}

/* ---- legacy 2-word context selector (phrase.h, kept until word.c switches over) ------------- */

static bool is_finite_verb(bool k, uint8_t c)
{
    return k && (c == EN_C_BE_SG || c == EN_C_BE || c == EN_C_MODAL || c == EN_C_HAVE || c == EN_C_DO);
}

static bool is_obj_det(bool k, uint8_t c)
{
    return k && (c == EN_C_PRO_OBJ || c == EN_C_REFL || c == EN_C_PRO_IT || c == EN_C_HER ||
                 c == EN_C_ART || c == EN_C_POSS || c == EN_C_DEM);
}

static bool is_plural_noun(const uint8_t *s, size_t n)
{
    static const char *const irreg[] = { "people", "children", "men", "women", "police", NULL };
    static const char *const excl[] = { "news", "always", "perhaps", "yes", NULL };
    static const char *const bad_suf[] = { "ss", "us", "is", "as", "os", NULL };

    if (in_list(s, n, irreg))
        return true;
    if (n < 2 || s[n - 1] != 's' || in_list(s, n, excl))
        return false;
    for (size_t i = 0; bad_suf[i] != NULL; i++)
        if (ends_with(s, n, bad_suf[i]))
            return false;
    return true;
}

static en_hg homograph_contraction(const uint8_t *prev, size_t np)
{
    static const char *const be_have_nt[] = {
        "isn't", "aren't", "wasn't", "weren't", "haven't", "hasn't", "hadn't", NULL
    };
    static const char *const s_contr[] = {
        "he's", "she's", "it's", "who's", "what's", "that's", "there's",
        "where's", "when's", "how's", NULL
    };

    if (is(prev, np, "let's"))
        return EN_HG_VERB;
    if (ends_with(prev, np, "n't"))
        return in_list(prev, np, be_have_nt) ? EN_HG_PAST : EN_HG_VERB;
    if (ends_with(prev, np, "'ll") || ends_with(prev, np, "'d"))
        return EN_HG_VERB;
    if (ends_with(prev, np, "'ve") || ends_with(prev, np, "'m") || ends_with(prev, np, "'re") ||
        in_list(prev, np, s_contr))
        return EN_HG_PAST;
    return EN_HG_NOUN;
}

static en_hg homograph_content(const uint8_t *prev, size_t np, const uint8_t *next, size_t nn,
                               bool nk, uint8_t nc)
{
    static const char *const preverb[] = {
        "always", "never", "often", "seldom", "usually", "rarely", "sometimes", "frequently",
        "already", "please", NULL
    };

    if (memchr(prev, '\'', np) != NULL)
        return homograph_contraction(prev, np);
    if (is_finite_verb(nk, nc) || is(next, nn, "of"))
        return EN_HG_NOUN;
    if (is_plural_noun(prev, np) || in_list(prev, np, preverb))
        return EN_HG_VERB;
    if (nn == 0)
        return EN_HG_NOUN;
    if (nk && (nc == EN_C_PRO_OBJ || nc == EN_C_PRO_IT || nc == EN_C_REFL || nc == EN_C_PARTICLE))
        return EN_HG_VERB;
    return EN_HG_NOUN;
}

static en_hg homograph_func(const uint8_t *prev, size_t np, uint8_t pc, const uint8_t *next,
                            size_t nn, bool nk, uint8_t nc)
{
    static const char *const plural_quant[] = {
        "all", "both", "many", "few", "several", "most", "some", "none", NULL
    };
    static const char *const past_light[] = {
        "get", "gets", "getting", "got", "gotten",
        "feel", "feels", "felt", "feeling",
        "seem", "seems", "seemed", "seeming",
        "look", "looks", "looked", "looking",
        "appear", "appears", "appeared", "appearing",
        "become", "becomes", "became", "becoming",
        "remain", "remains", "remained", "remaining",
        "stay", "stays", "stayed", "staying", NULL
    };

    if (pc == EN_C_HAVE || pc == EN_C_BE_SG || pc == EN_C_BE)
        return EN_HG_PAST;
    if (is(prev, np, "to") || is(prev, np, "who") || pc == EN_C_MODAL || pc == EN_C_DO ||
        pc == EN_C_PRO_SUBJ)
        return EN_HG_VERB;
    if (pc == EN_C_PRO_IT)
        return EN_HG_PAST;
    if (pc == EN_C_QUANT) {
        if (nn == 0 || is_finite_verb(nk, nc) || is(next, nn, "of") || !in_list(prev, np, plural_quant))
            return EN_HG_NOUN;
        return EN_HG_VERB;
    }
    if (pc == EN_C_NOT) {
        if (nn != 0 && (is_obj_det(nk, nc) ||
                        (nk && (nc == EN_C_PARTICLE || nc == EN_C_PREP || nc == EN_C_PREP_LONG) &&
                         !is(next, nn, "of"))))
            return EN_HG_VERB;
        return EN_HG_NOUN;
    }
    if (pc == EN_C_LIGHT)
        return in_list(prev, np, past_light) ? EN_HG_PAST : EN_HG_NOUN;
    if (pc == EN_C_ART || pc == EN_C_POSS || pc == EN_C_HER || pc == EN_C_PREP ||
        pc == EN_C_PREP_LONG || pc == EN_C_DEM || is(prev, np, "whose"))
        return EN_HG_NOUN;
    if (nk && (nc == EN_C_PRO_OBJ || nc == EN_C_PRO_IT || nc == EN_C_HER ||
               nc == EN_C_REFL || nc == EN_C_PARTICLE) &&
        (pc == EN_C_COORD || pc == EN_C_THAT))
        return EN_HG_VERB;
    if (nn == 0 || is_finite_verb(nk, nc) || is(next, nn, "of"))
        return EN_HG_NOUN;
    return EN_HG_NONE;
}

en_hg en_homograph(const clarus_langdata *d, const uint8_t *prev, size_t np, const uint8_t *next,
                   size_t nn, bool first)
{
    uint8_t pc = EN_C_CONTENT, nc = EN_C_CONTENT;
    uint16_t pa = 0, na = 0;
    bool pk = np != 0 && en_func_lookup_pack(d, prev, np, &pc, &pa, NULL);
    bool nk = nn != 0 && en_func_lookup_pack(d, next, nn, &nc, &na, NULL);

    if (np != 0) {
        if (pk && pc != EN_C_CONTENT)
            return homograph_func(prev, np, pc, next, nn, nk, nc);
        return homograph_content(prev, np, next, nn, nk, nc);
    }
    if (first && nk) {
        if (nc == EN_C_PRO_IT || nc == EN_C_PRO_OBJ || nc == EN_C_HER || nc == EN_C_REFL ||
            nc == EN_C_ART || nc == EN_C_POSS || nc == EN_C_DEM || nc == EN_C_PARTICLE)
            return EN_HG_VERB;          /* an imperative before its object or particle */
        if (is_finite_verb(nk, nc) || is(next, nn, "of"))
            return EN_HG_NOUN;          /* a subject before its verb or "of" complement */
    }
    return EN_HG_NONE;
}
