/*
 * lang/en/src/pos.c -- deterministic pure-C11 English phrase/sentence Viterbi POS tagger.
 *
 * Contract: pos.h. Combines pack closed-class data (`table/func`), Open English WordNet verb
 * forms (`table/verbs`), English morphological/orthographic cues (quirk-1985 appendix I), a
 * 26-tag integer bigram Viterbi decoder, and bounded clause-level syntactic passes (inverted
 * questions, auxiliary chains across negation/adverbs, relative clauses, imperatives,
 * causative bare infinitives, coordination propagation, and past-tense narrative discourse).
 */
#include <string.h>

#include "base/scratch.h"
#include "pos.h"
#include "text/lex.h"

enum {
    POS_WIN      = 64,   /* max words per Viterbi window (bounds its scratch lattice) */
    POS_OVERLAP  = 8,    /* overlap between consecutive windows on very long inputs  */
    POS_KEY_MAX  = 64,
    POS_NEG_INF  = -30000
};

/* ---- tag names ------------------------------------------------------------------------------ */

static const char *const tag_names[EN_POS_N] = {
    "NOUN_SG", "NOUN_PL", "PROPER_SG",
    "VERB_BASE", "VERB_3SG", "VERB_PAST", "VERB_PART", "VERB_ING",
    "ADJ", "ADV", "DET", "QUANT_PL", "PREP", "TO", "PART",
    "PRON_SUBJ_SG", "PRON_SUBJ_PL", "PRON_OBJ",
    "AUX_BE", "AUX_HAVE", "AUX_DO", "MODAL",
    "CONJ_COORD", "REL_SUB", "NUM", "NEG"
};

const char *en_pos_tag_name(en_pos_tag tag)
{
    return (unsigned)tag < EN_POS_N ? tag_names[tag] : "UNKNOWN";
}

/* ---- small string utilities (no ctype.h / locale) ------------------------------------------- */

static int cmp_key(const uint8_t *k, size_t m, const char *w)
{
    size_t n = strlen(w);
    size_t l = m < n ? m : n;
    int c = memcmp(k, w, l);

    return c != 0 ? c : (m > n) - (m < n);
}

static bool key_is(const uint8_t *k, size_t m, const char *w)
{
    return strlen(w) == m && memcmp(k, w, m) == 0;
}

static bool key_ends(const uint8_t *k, size_t m, const char *suf)
{
    size_t n = strlen(suf);

    return m >= n && memcmp(k + m - n, suf, n) == 0;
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

/* ---- curated closed-class and morphological word tables (strictly ASCII-sorted) ------------- */
/* Authored from standard English grammar (quirk-1985 chs. 3, 5, 6, 8, 9, 13, 14, 16, app. I).   */

static const char *const tbl_indef_sg[] = {
    "anybody", "anyone", "anything", "everybody", "everyone", "everything",
    "nobody", "noone", "nothing", "somebody", "someone", "something"
};

static const char *const tbl_num_pl[] = {
    "billion", "dozen", "eight", "eighteen", "eighty", "eleven", "fifteen", "fifty",
    "five", "forty", "four", "fourteen", "hundred", "million", "nine", "nineteen",
    "ninety", "seven", "seventeen", "seventy", "six", "sixteen", "sixty", "ten",
    "thirteen", "thirty", "thousand", "three", "twelve", "twenty", "two", "zero"
};

static const char *const tbl_ordinal[] = {
    "eighth", "fifth", "first", "fourth", "last", "next", "ninth",
    "second", "seventh", "single", "sixth", "tenth", "third"
};

static const char *const tbl_quant_pl[] = {
    "all", "any", "both", "few", "fewer", "many", "more", "most", "no", "none", "several", "some"
};

static const char *const tbl_deg_adv[] = {
    "completely", "deeply", "exceedingly", "extremely", "fairly", "highly",
    "less", "more", "most", "perfectly", "pretty", "quite", "rather",
    "really", "remarkably", "so", "still", "too", "totally", "truly",
    "very", "wholly"
};

static const char *const tbl_adv_common[] = {
    "abroad", "again", "ago", "ahead", "almost", "already", "also", "always",
    "away", "earlier", "else", "enough", "even", "ever", "forever", "frequently",
    "here", "however", "instead", "just", "later", "maybe", "nearby", "nearly",
    "never", "now", "often", "once", "only", "perhaps", "please", "previously",
    "rarely", "really", "seldom", "sometimes", "soon", "still", "then", "there",
    "therefore", "today", "together", "tomorrow", "tonight", "too", "twice",
    "usually", "very", "well", "yesterday", "yet"
};

static const char *const tbl_ly_non_adv[] = {
    "alley", "ally", "apply", "belly", "billy", "bully", "burly", "chilly",
    "comply", "costly", "curly", "daily", "deadly", "dolly", "early", "elderly",
    "emily", "family", "fly", "folly", "friendly", "galley", "ghastly", "gully",
    "holly", "holy", "hourly", "imply", "italy", "jelly", "jolly", "july",
    "kelly", "likely", "lily", "lively", "lonely", "lovely", "manly", "molly",
    "monthly", "multiply", "nightly", "oily", "only", "orderly", "polly", "rally",
    "rely", "reply", "sally", "scaly", "scholarly", "silly", "supply", "surly",
    "tally", "timely", "trolley", "ugly", "unlikely", "valley", "wally", "weekly",
    "worldly", "yearly"
};

static const char *const tbl_ly_adj[] = {
    "chilly", "costly", "curly", "daily", "deadly", "early", "elderly", "friendly",
    "ghastly", "holy", "hourly", "jolly", "likely", "lively", "lonely", "lovely",
    "manly", "monthly", "nightly", "oily", "orderly", "scaly", "scholarly", "silly",
    "timely", "ugly", "unlikely", "weekly", "worldly", "yearly"
};

static const char *const tbl_irreg_pl[] = {
    "alumni", "cattle", "children", "clergy", "criteria", "deer",
    "feet", "folk", "folks", "geese", "men", "mice", "oxen",
    "people", "phenomena", "police", "sheep", "staff", "teeth", "women"
};

/* Common singular proper names and uncountable/singular nouns ending in -s (beyond -ss/-us/-is/-as/-os/-ics). */
static const char *const tbl_sg_s_word[] = {
    "adams", "algiers", "athens", "banks", "barbados", "barnes", "belarus", "brussels",
    "burns", "cannes", "chambers", "charles", "collins", "crossroads", "cyprus", "diabetes",
    "edwards", "evans", "flanders", "giles", "hayes", "headquarters", "honduras", "hughes",
    "james", "jenkins", "jones", "jules", "laos", "lens", "lourdes", "lyons", "mars",
    "marseilles", "mauritius", "means", "measles", "miles", "molasses", "mumps", "myers",
    "nantes", "naples", "news", "niles", "peters", "rabies", "reims", "richards", "roberts",
    "rogers", "sanders", "series", "shingles", "simmons", "species", "stevens", "summers",
    "tunis", "uranus", "venus", "versailles", "wales", "walters", "williams", "winters", "yves"
};

/* Common irregular past-tense finite verbs (also participles where marked in tbl_irreg_part). */
static const char *const tbl_irreg_past[] = {
    "ate", "became", "began", "bent", "blew", "bought", "broke", "brought", "built",
    "came", "caught", "chose", "crept", "dealt", "drank", "drove", "fed", "fell", "felt",
    "fled", "flew", "forgave", "forgot", "fought", "found", "froze", "gave", "got", "grew",
    "heard", "held", "hid", "kept", "knew", "laid", "led", "left", "lent", "lost", "made",
    "meant", "met", "paid", "ran", "rode", "rose", "said", "sang", "sank", "sat", "saw",
    "sent", "shook", "slept", "sold", "sought", "spent", "spoke", "stole", "stood", "swam",
    "swept", "taught", "thought", "threw", "told", "took", "understood", "went", "wept",
    "won", "wore", "wrote"
};

static const char *const tbl_irreg_part[] = {
    "beaten", "become", "begun", "bent", "bitten", "blown", "bought", "broken", "brought",
    "built", "caught", "chosen", "come", "crept", "dealt", "done", "drawn", "driven", "drunk",
    "eaten", "fallen", "fed", "felt", "fled", "flown", "forgiven", "forgotten", "fought",
    "found", "frozen", "given", "gone", "got", "gotten", "grown", "heard", "held", "hidden",
    "kept", "known", "laid", "led", "left", "lent", "lost", "made", "meant", "met", "paid",
    "ridden", "risen", "run", "said", "sat", "seen", "sent", "shaken", "shown", "slept",
    "sold", "sought", "spent", "spoken", "stolen", "stood", "sung", "sunk", "swept", "swum",
    "taken", "taught", "thought", "thrown", "told", "understood", "wept", "won", "worn", "written"
};

/* Invariable verbs whose base, past, and past participle share one spelling. */
static const char *const tbl_invar_verb[] = {
    "beat", "bet", "bid", "broadcast", "burst", "cast", "cost", "cut", "fit", "hit",
    "hurt", "knit", "let", "misread", "put", "quit", "read", "reread", "rid", "set",
    "shed", "shut", "split", "spread", "thrust", "upset", "wed", "wet"
};

/* High-frequency adjectives (helps NP boundaries and predicative complements). */
static const char *const tbl_adj_common[] = {
    "able", "acoustic", "ancient", "angry", "bad", "best", "better", "big", "bigger",
    "bitter", "black", "blazing", "blue", "brief", "bright", "brown", "calm", "cheap",
    "chief", "civil", "clean", "clear", "cold", "common", "cool", "dark", "dead", "deep",
    "deeper", "dirty", "domestic", "double", "dry", "early", "electric", "empty", "entire",
    "equal", "fair", "false", "fast", "fatal", "fierce", "final", "fine", "flat", "formal",
    "free", "fresh", "freshwater", "full", "furious", "global", "golden", "good", "gray",
    "great", "greater", "green", "grey", "hard", "harsh", "heated", "heavy", "high", "higher",
    "hot", "huge", "human", "junior", "large", "larger", "late", "legal", "light", "little",
    "local", "long", "longer", "loud", "low", "lower", "loyal", "main", "major", "massive",
    "medical", "metallic", "mild", "minor", "modern", "molten", "moral", "narrow", "nasty",
    "new", "newer", "nice", "noisy", "old", "older", "open", "orange", "other", "own",
    "pale", "pink", "plain", "polite", "poor", "prime", "private", "public", "pure", "purple",
    "quick", "quiet", "rare", "raw", "ready", "real", "recent", "red", "rich", "right",
    "rough", "round", "royal", "rural", "safe", "salty", "same", "senior", "sharp", "short",
    "shorter", "silver", "simple", "skilled", "slight", "slow", "small", "smaller", "smooth",
    "social", "soft", "solid", "sour", "square", "strange", "striped", "strong", "stronger",
    "sudden", "sure", "sweet", "tall", "terrible", "thick", "thin", "tiny", "total", "true",
    "ugly", "upright", "urban", "vast", "vertical", "violent", "viral", "vital", "warm",
    "weak", "weaker", "weird", "wet", "white", "whole", "wide", "wild", "worse", "worst",
    "wrong", "yellow", "young"
};

/* Heteronyms that can serve as adjectives (must stay ADJ-eligible even if table/verbs says "verb"). */
static const char *const tbl_adj_heteronym[] = {
    "abstract", "agape", "aged", "agglomerate", "alternate", "animate", "appropriate",
    "approximate", "articulate", "associate", "beloved", "blessed", "bowed", "close",
    "compact", "complex", "confederate", "conglomerate", "consummate", "content",
    "coordinate", "crooked", "cursed", "degenerate", "deliberate", "desiccate", "desolate",
    "diffuse", "dogged", "duplicate", "elaborate", "frequent", "gallant", "graduate",
    "intimate", "invalid", "jagged", "learned", "legged", "live", "minute", "moderate",
    "naked", "number", "pasty", "perfect", "precipitate", "present", "ragged", "rugged",
    "sacred", "separate", "subject", "subordinate", "triplicate", "upset", "wicked", "wretched"
};

/* Words where sentence-initial bare-NP imperative should NOT override ADJ/NOUN modifier reading. */
static const char *const tbl_adj_first[] = {
    "abstract", "aged", "alternate", "animate", "appropriate", "approximate", "articulate",
    "beloved", "blessed", "bowed", "close", "compact", "complex", "consummate", "content",
    "crooked", "cursed", "degenerate", "deliberate", "desolate", "diffuse", "dogged",
    "duplicate", "elaborate", "frequent", "gallant", "intimate", "invalid", "jagged",
    "learned", "legged", "live", "minute", "moderate", "naked", "pasty", "perfect",
    "polish", "present", "ragged", "rugged", "sacred", "separate", "subordinate",
    "triplicate", "upset", "wicked", "wretched"
};

/* -ed words that are overwhelmingly adjectives (2-syllable -Xd) unless explicitly verbal. */
static const char *const tbl_ed_always_adj[] = {
    "beloved", "jagged", "naked", "ragged", "rugged", "sacred", "wicked", "wretched"
};

/* -ed words that genuinely alternate between 2-syl adjective and 1-syl past/participle verb. */
static const char *const tbl_ed_alternating[] = {
    "aged", "blessed", "bowed", "crooked", "cursed", "dogged", "learned", "legged"
};

/* Copular / linking verbs (may take predicative ADJ across adverbs, quirk-1985 ch. 16). */
static const char *const tbl_copula[] = {
    "appear", "appeared", "appears", "became", "become", "becomes",
    "feel", "feels", "felt", "get", "gets", "got", "gotten",
    "grew", "grow", "grows", "look", "looked", "looks",
    "remain", "remained", "remains", "seem", "seemed", "seems",
    "smell", "smelled", "smells", "smelt", "sound", "sounded", "sounds",
    "stay", "stayed", "stays", "taste", "tasted", "tastes",
    "turn", "turned", "turns", "went"
};

/* Causative and perception verbs taking NP + bare infinitive (quirk-1985 ch. 16). */
static const char *const tbl_causative[] = {
    "feel", "felt", "had", "has", "have", "hear", "heard",
    "help", "helped", "helps", "let", "lets", "made", "make", "makes",
    "saw", "see", "sees", "watch", "watched", "watches"
};

/* -ing words frequently used as concrete singular nouns ("the building houses a museum"). */
static const char *const tbl_ing_noun[] = {
    "banking", "building", "ceiling", "clothing", "darling", "ending", "evening",
    "feeling", "finding", "fishing", "funding", "gaming", "heating", "housing",
    "lighting", "meaning", "meeting", "morning", "opening", "painting", "parking",
    "pudding", "setting", "shilling", "shipping", "sibling", "spending", "sterling",
    "training", "viking", "warning", "wedding"
};

/* Non-gerund words ending in -ing. */
static const char *const tbl_not_ing[] = {
    "anything", "bring", "cling", "during", "everything", "fling", "king",
    "nothing", "ring", "sing", "sling", "something", "spring", "sting",
    "string", "swing", "thing", "wing", "wring"
};

/* Non-past words ending in -ed. */
static const char *const tbl_not_ed[] = {
    "bed", "biped", "bled", "bread", "bred", "breed", "creed", "dead", "deed",
    "dread", "exceed", "fed", "feed", "fled", "freed", "greed", "hatred", "head",
    "heed", "hundred", "indeed", "kindred", "lead", "led", "meed", "moped", "need",
    "proceed", "read", "red", "reed", "seed", "shed", "shred", "sled", "sped",
    "speed", "spread", "stead", "steed", "succeed", "thread", "tread", "wed", "weed"
};

/* Past-time discourse markers (quirk-1985 ch. 8). */
static const char *const tbl_past_cues[] = {
    "ago", "already", "earlier", "once", "previously", "recently", "yesterday"
};

static const char *const tbl_time_units[] = {
    "april", "august", "autumn", "december", "fall", "february", "friday", "january",
    "july", "june", "march", "may", "monday", "month", "night", "november", "october",
    "saturday", "september", "spring", "summer", "sunday", "thursday", "time",
    "tuesday", "wednesday", "week", "weekend", "winter", "year"
};

static const char *const tbl_habitual[] = {
    "always", "daily", "each", "every", "monthly", "often", "regularly", "usually", "weekly"
};

/* Directional prepositions/particles commonly following intransitive "dove". */
static const char *const tbl_dove_dir[] = {
    "back", "deep", "down", "for", "headfirst", "in", "into", "off", "out", "over", "through", "under"
};

/* Intransitive-friendly heteronym bases (for 2-word title guard). */
static const char *const tbl_intrans_s[] = {
    "conflicts", "graduates", "lives", "objects", "protests", "rebels"
};

/* ---- pack verb table query ------------------------------------------------------------------ */

/* Query pack "table/verbs": 0 absent/non-verb, 1 pure verb, 2 verb-noun. Sets *has_table. */
static int lookup_verb_table(const clarus_langdata *d, const uint8_t *s, size_t n, bool *has_table)
{
    const clarus_pk_dirent *e = d != NULL ? clarus_pack_find(&d->pack, "table/verbs") : NULL;
    const clarus_pk_table *t;
    const uint8_t *f;
    size_t len = 0;
    int row;

    *has_table = (e != NULL);
    if (e == NULL || n == 0)
        return 0;
    t = (const clarus_pk_table *)clarus_pack_data(&d->pack, e);
    if (t == NULL)
        return 0;
    row = clarus_pk_table_find(t, e->size, s, n);
    if (row < 0)
        return 0;
    f = clarus_pk_table_cell(t, e->size, (uint32_t)row, 1, &len);
    if (f == NULL)
        return 0;
    return (len == 9 && memcmp(f, "verb-noun", 9) == 0) ? 2 : 1;
}

static bool is_singular_s_ending(const uint8_t *s, size_t n)
{
    if (n < 2 || s[n - 1] != 's')
        return false;
    if (IN_TBL(s, n, tbl_sg_s_word))
        return true;
    if (key_ends(s, n, "ss") || key_ends(s, n, "us") || key_ends(s, n, "is") ||
        key_ends(s, n, "as") || key_ends(s, n, "os") || key_ends(s, n, "ics"))
        return true;
    return false;
}

static bool looks_plural_s(const uint8_t *s, size_t n)
{
    if (IN_TBL(s, n, tbl_irreg_pl))
        return true;
    if (n < 3 || s[n - 1] != 's' || is_singular_s_ending(s, n))
        return false;
    if (memchr(s, '\'', n) != NULL)
        return false;
    return true;
}

static bool is_noun_suffix(const uint8_t *s, size_t n)
{
    return (n >= 5 && (key_ends(s, n, "tion") || key_ends(s, n, "sion") ||
                       key_ends(s, n, "ment") || key_ends(s, n, "ness") ||
                       key_ends(s, n, "ance") || key_ends(s, n, "ence") ||
                       key_ends(s, n, "ship") || key_ends(s, n, "hood") ||
                       key_ends(s, n, "ture") || key_ends(s, n, "logy") ||
                       key_ends(s, n, "graphy"))) ||
           (n >= 4 && (key_ends(s, n, "ity") || key_ends(s, n, "ism") ||
                       key_ends(s, n, "ist") || key_ends(s, n, "dom") ||
                       key_ends(s, n, "ery") || key_ends(s, n, "ory") ||
                       key_ends(s, n, "eer")));
}

static bool is_noun_pl_suffix(const uint8_t *s, size_t n)
{
    return n >= 6 && s[n - 1] == 's' &&
           (key_ends(s, n, "tions") || key_ends(s, n, "sions") ||
            key_ends(s, n, "ments") || key_ends(s, n, "nesses") ||
            key_ends(s, n, "ities") || key_ends(s, n, "ances") ||
            key_ends(s, n, "ences") || key_ends(s, n, "ships") ||
            key_ends(s, n, "isms") || key_ends(s, n, "ists"));
}

/* Common nouns ending in -ic/-al/-ial/-ive/-ary that should not lose NOUN_SG to ADJ suffix scoring. */
static const char *const tbl_adj_suf_noun[] = {
    "animal", "arrival", "boundary", "burial", "canal", "canary", "capital", "cemetery",
    "clinic", "critic", "crystal", "detective", "diary", "dictionary", "directive", "editorial",
    "executive", "fabric", "festival", "graphic", "hospital", "journal", "library", "logic",
    "magic", "mammal", "manual", "material", "medal", "metal", "military", "mineral", "music",
    "narrative", "objective", "official", "panic", "pedal", "petal", "picnic", "pistol",
    "plastic", "principal", "public", "relative", "representative", "rival", "salary", "sandal",
    "scandal", "secretary", "signal", "summary", "survival", "terminal", "topic", "traffic",
    "trial", "tunic"
};

static bool is_strong_adj_suffix(const uint8_t *s, size_t n)
{
    return (n >= 5 && (key_ends(s, n, "ious") || key_ends(s, n, "eous") ||
                       key_ends(s, n, "less") || key_ends(s, n, "able") ||
                       key_ends(s, n, "ible") || key_ends(s, n, "ical") ||
                       key_ends(s, n, "ful"))) ||
           (n >= 4 && (key_ends(s, n, "ous") || key_ends(s, n, "ish")));
}

static bool is_adj_suffix(const uint8_t *s, size_t n)
{
    return is_strong_adj_suffix(s, n) ||
           (n >= 4 && (key_ends(s, n, "ive") || key_ends(s, n, "ary") ||
                       key_ends(s, n, "ial") || key_ends(s, n, "ic") ||
                       key_ends(s, n, "al")));
}

/* Fallback closed-class classifier when `d == NULL` (table/func unavailable). */
static bool fallback_func_lookup(const uint8_t *s, size_t n, uint8_t *cls, uint16_t *attr)
{
    static const struct { const char *w; uint8_t c; uint16_t a; } F[] = {
        { "a", EN_C_ART, 0 }, { "an", EN_C_ART, 0 }, { "the", EN_C_ART, 0 },
        { "am", EN_C_BE_SG, 0 }, { "is", EN_C_BE_SG, 0 }, { "was", EN_C_BE_SG, 0 },
        { "are", EN_C_BE, 0 }, { "were", EN_C_BE, 0 }, { "be", EN_C_BE, 0 },
        { "been", EN_C_BE, 0 }, { "being", EN_C_BE, 0 },
        { "have", EN_C_HAVE, 0 }, { "has", EN_C_HAVE, 0 }, { "had", EN_C_HAVE, 0 },
        { "do", EN_C_DO, 0 }, { "does", EN_C_DO, 0 }, { "did", EN_C_DO, 0 },
        { "can", EN_C_MODAL, 0 }, { "could", EN_C_MODAL, 0 }, { "may", EN_C_MODAL, 0 },
        { "might", EN_C_MODAL, 0 }, { "must", EN_C_MODAL, 0 }, { "shall", EN_C_MODAL, 0 },
        { "should", EN_C_MODAL, 0 }, { "will", EN_C_MODAL, 0 }, { "would", EN_C_MODAL, 0 },
        { "and", EN_C_COORD, 0 }, { "or", EN_C_COORD, 0 }, { "but", EN_C_COORD, 0 },
        { "nor", EN_C_COORD, 0 },
        { "to", EN_C_PREP, 0 }, { "of", EN_C_PREP, 0 }, { "in", EN_C_PREP, EN_A_PARTICLE },
        { "on", EN_C_PREP, EN_A_PARTICLE }, { "at", EN_C_PREP, 0 }, { "for", EN_C_PREP, 0 },
        { "from", EN_C_PREP, 0 }, { "with", EN_C_PREP, 0 }, { "by", EN_C_PREP, EN_A_PARTICLE },
        { "into", EN_C_PREP_LONG, 0 }, { "between", EN_C_PREP_LONG, 0 },
        { "up", EN_C_PREP, EN_A_PARTICLE }, { "down", EN_C_PREP, EN_A_PARTICLE },
        { "out", EN_C_PREP, EN_A_PARTICLE }, { "off", EN_C_PREP, EN_A_PARTICLE },
        { "aside", EN_C_PARTICLE, 0 }, { "away", EN_C_PARTICLE, 0 },
        { "that", EN_C_THAT, 0 }, { "not", EN_C_NOT, 0 },
        { "i", EN_C_PRO_SUBJ, 0 }, { "he", EN_C_PRO_SUBJ, 0 }, { "she", EN_C_PRO_SUBJ, 0 },
        { "we", EN_C_PRO_SUBJ, 0 }, { "they", EN_C_PRO_SUBJ, 0 }, { "you", EN_C_PRO_SUBJ, EN_A_OBJ },
        { "it", EN_C_PRO_IT, 0 }, { "her", EN_C_HER, 0 },
        { "me", EN_C_PRO_OBJ, 0 }, { "him", EN_C_PRO_OBJ, 0 }, { "them", EN_C_PRO_OBJ, 0 },
        { "us", EN_C_PRO_OBJ, 0 },
        { "my", EN_C_POSS, 0 }, { "his", EN_C_POSS, 0 }, { "its", EN_C_POSS, 0 },
        { "our", EN_C_POSS, 0 }, { "their", EN_C_POSS, 0 }, { "your", EN_C_POSS, 0 },
        { "this", EN_C_DEM, 0 }, { "these", EN_C_DEM, 0 }, { "those", EN_C_DEM, 0 },
        { "who", EN_C_WH, 0 }, { "which", EN_C_WH, 0 }, { "what", EN_C_WH, 0 },
        { "whose", EN_C_WH, 0 }, { "where", EN_C_WH, 0 }, { "when", EN_C_WH, 0 },
        { "all", EN_C_QUANT, 0 }, { "both", EN_C_QUANT, 0 }, { "each", EN_C_QUANT, 0 },
        { "every", EN_C_QUANT, 0 }, { "many", EN_C_QUANT, 0 }, { "some", EN_C_QUANT, 0 },
        { "any", EN_C_QUANT, 0 }, { "no", EN_C_QUANT, 0 }
    };

    for (size_t i = 0; i < sizeof F / sizeof F[0]; i++)
        if (key_is(s, n, F[i].w)) {
            *cls = F[i].c;
            *attr = F[i].a;
            return true;
        }
    return false;
}

static bool func_lookup(const clarus_langdata *d, const uint8_t *s, size_t n, uint8_t *cls, uint16_t *attr)
{
    if (d != NULL)
        return en_func_lookup_pack(d, s, n, cls, attr, NULL);
    return fallback_func_lookup(s, n, cls, attr);
}

/* ---- lexical emission scorer ---------------------------------------------------------------- */

static void set_all(int16_t e[EN_POS_N], int16_t v)
{
    for (int t = 0; t < EN_POS_N; t++)
        e[t] = v;
}

static void raise_score(int16_t *slot, int16_t v)
{
    if (v > *slot)
        *slot = v;
}

/* Score a contraction token containing '\''. */
static void emit_contraction(const uint8_t *s, size_t n, int16_t e[EN_POS_N])
{
    static const char *const be_nt[] = { "ain't", "aren't", "isn't", "wasn't", "weren't" };
    static const char *const have_nt[] = { "hadn't", "hasn't", "haven't" };
    static const char *const do_nt[] = { "didn't", "doesn't", "don't" };
    static const char *const s_pron[] = {
        "he's", "how's", "it's", "she's", "that's", "there's", "what's", "when's", "where's", "who's"
    };

    set_all(e, -1800);
    if (key_is(s, n, "'em")) {
        e[EN_POS_PRON_OBJ] = 1000;
        return;
    }
    if (key_is(s, n, "'cause")) {
        e[EN_POS_REL_SUB] = 1000;
        return;
    }
    if (key_is(s, n, "let's")) {
        e[EN_POS_MODAL] = 1000;
        return;
    }
    if (key_ends(s, n, "'ve")) {
        e[EN_POS_AUX_HAVE] = 1000;
        return;
    }
    if (key_ends(s, n, "n't")) {
        if (IN_TBL(s, n, be_nt))
            e[EN_POS_AUX_BE] = 1000;
        else if (IN_TBL(s, n, have_nt))
            e[EN_POS_AUX_HAVE] = 1000;
        else if (IN_TBL(s, n, do_nt))
            e[EN_POS_AUX_DO] = 1000;
        else
            e[EN_POS_MODAL] = 1000;
        return;
    }
    if (key_ends(s, n, "'ll")) {
        e[EN_POS_MODAL] = 1000;
        return;
    }
    if (key_ends(s, n, "'d")) {
        e[EN_POS_MODAL] = 850;
        e[EN_POS_AUX_HAVE] = 800;
        return;
    }
    if (key_ends(s, n, "'m") || key_ends(s, n, "'re")) {
        e[EN_POS_AUX_BE] = 1000;
        return;
    }
    if (IN_TBL(s, n, s_pron)) {
        e[EN_POS_AUX_HAVE] = 850;
        e[EN_POS_AUX_BE] = 850;
        return;
    }
    if (key_ends(s, n, "'s") || (n >= 2 && s[n - 1] == '\'' && s[n - 2] == 's')) {
        e[EN_POS_DET] = 850;
        e[EN_POS_AUX_BE] = 520;
        e[EN_POS_AUX_HAVE] = 520;
        e[EN_POS_NOUN_SG] = 200;
        return;
    }
    if (key_ends(s, n, "in'")) {
        e[EN_POS_VERB_ING] = 850;
        return;
    }
    e[EN_POS_NOUN_SG] = 400;
    e[EN_POS_PROPER_SG] = 400;
}

/* Score a light/saying verb from table/func (`EN_C_LIGHT`). */
static void emit_light(const uint8_t *s, size_t n, int16_t e[EN_POS_N])
{
    static const char *const noun_ok[] = {
        "answer", "answers", "fall", "falls", "feel", "feels", "go", "goes",
        "keep", "look", "looks", "make", "makes", "remains", "replies", "reply",
        "say", "smell", "smells", "sound", "sounds", "stay", "stays", "take",
        "takes", "taste", "tastes", "turn", "turns"
    };

    set_all(e, -1400);
    if (key_ends(s, n, "ing")) {
        e[EN_POS_VERB_ING] = 900;
        e[EN_POS_ADJ] = 450;
        e[EN_POS_NOUN_SG] = 400;
        return;
    }
    if (IN_TBL(s, n, tbl_irreg_past) || key_ends(s, n, "ed") || key_is(s, n, "smelt")) {
        e[EN_POS_VERB_PAST] = 950;
        if (IN_TBL(s, n, tbl_irreg_part) || key_ends(s, n, "ed") || key_is(s, n, "smelt"))
            e[EN_POS_VERB_PART] = 880;
        return;
    }
    if (IN_TBL(s, n, tbl_irreg_part)) {
        e[EN_POS_VERB_PART] = 950;
        return;
    }
    if (n >= 3 && s[n - 1] == 's') {
        e[EN_POS_VERB_3SG] = 920;
        if (IN_TBL(s, n, noun_ok))
            e[EN_POS_NOUN_PL] = 520;
        return;
    }
    e[EN_POS_VERB_BASE] = 920;
    if (IN_TBL(s, n, noun_ok))
        e[EN_POS_NOUN_SG] = 520;
}

/* Compute lexical emission scores for token `w` at position `idx` of a window. */
static void emit_token(const clarus_langdata *d, const en_pos_word *w, uint32_t idx,
                       int16_t e[EN_POS_N])
{
    const uint8_t *s = w->s;
    size_t n = w->n;
    uint8_t fcls = EN_C_CONTENT;
    uint16_t fattr = 0;
    bool has_vt = false;
    int vkind;

    if (n == 0) {
        set_all(e, 0);
        return;
    }
    if (w->letter) {
        set_all(e, -1800);
        e[EN_POS_PROPER_SG] = 950;
        e[EN_POS_NOUN_SG] = 550;
        return;
    }
    if (memchr(s, '\'', n) != NULL) {
        emit_contraction(s, n, e);
        return;
    }
    if (key_is(s, n, "cannot")) {
        set_all(e, -1800);
        e[EN_POS_MODAL] = 1000;
        return;
    }

    /* Closed-class function words (table/func). */
    if (func_lookup(d, s, n, &fcls, &fattr) && fcls != EN_C_CONTENT) {
        set_all(e, -1800);
        switch (fcls) {
        case EN_C_ART:
        case EN_C_POSS:
            e[EN_POS_DET] = 1000;
            return;
        case EN_C_HER:
            e[EN_POS_DET] = 860;
            e[EN_POS_PRON_OBJ] = 820;
            return;
        case EN_C_BE_SG:
        case EN_C_BE:
            e[EN_POS_AUX_BE] = 1000;
            if (key_is(s, n, "been")) e[EN_POS_VERB_PART] = 550;
            if (key_is(s, n, "being")) e[EN_POS_VERB_ING] = 550;
            return;
        case EN_C_HAVE:
            e[EN_POS_AUX_HAVE] = 950;
            if (key_is(s, n, "have")) e[EN_POS_VERB_BASE] = 750;
            else if (key_is(s, n, "has")) e[EN_POS_VERB_3SG] = 750;
            else if (key_is(s, n, "had")) { e[EN_POS_VERB_PAST] = 780; e[EN_POS_VERB_PART] = 720; }
            else if (key_is(s, n, "having")) e[EN_POS_VERB_ING] = 820;
            return;
        case EN_C_DO:
            e[EN_POS_AUX_DO] = 950;
            if (key_is(s, n, "do")) e[EN_POS_VERB_BASE] = 650;
            else if (key_is(s, n, "does")) e[EN_POS_VERB_3SG] = 650;
            else if (key_is(s, n, "did")) e[EN_POS_VERB_PAST] = 650;
            return;
        case EN_C_MODAL:
            e[EN_POS_MODAL] = 1000;
            if (key_is(s, n, "will") || key_is(s, n, "might"))
                e[EN_POS_NOUN_SG] = 200;
            return;
        case EN_C_COORD:
            e[EN_POS_CONJ_COORD] = 1000;
            return;
        case EN_C_PREP:
        case EN_C_PREP_LONG:
            if (key_is(s, n, "to")) {
                e[EN_POS_TO] = 1000;
                return;
            }
            e[EN_POS_PREP] = 950;
            if ((fattr & EN_A_OPENER) != 0)
                e[EN_POS_REL_SUB] = 920;
            if ((fattr & EN_A_PARTICLE) != 0)
                e[EN_POS_PART] = 860;
            if (key_is(s, n, "like"))
                e[EN_POS_VERB_BASE] = 760;
            if (key_is(s, n, "past") || key_is(s, n, "round") || key_is(s, n, "near") ||
                key_is(s, n, "opposite")) {
                e[EN_POS_ADJ] = 620;
                e[EN_POS_NOUN_SG] = 520;
            }
            return;
        case EN_C_PARTICLE:
            e[EN_POS_PART] = 950;
            e[EN_POS_ADV] = 780;
            if (key_is(s, n, "back")) {
                e[EN_POS_NOUN_SG] = 620;
                e[EN_POS_ADJ] = 620;
                e[EN_POS_VERB_BASE] = 520;
            }
            return;
        case EN_C_SUB:
            e[EN_POS_REL_SUB] = 950;
            if (key_is(s, n, "so") || key_is(s, n, "once"))
                e[EN_POS_ADV] = 820;
            return;
        case EN_C_THAT:
            e[EN_POS_REL_SUB] = 780;
            e[EN_POS_DET] = 760;
            e[EN_POS_PRON_SUBJ_SG] = 680;
            e[EN_POS_PRON_OBJ] = 580;
            return;
        case EN_C_PRO_SUBJ:
            if (key_is(s, n, "he") || key_is(s, n, "she"))
                e[EN_POS_PRON_SUBJ_SG] = 1000;
            else {
                e[EN_POS_PRON_SUBJ_PL] = 1000;
                if (key_is(s, n, "you"))
                    e[EN_POS_PRON_OBJ] = 880;
            }
            return;
        case EN_C_PRO_IT:
            e[EN_POS_PRON_SUBJ_SG] = 920;
            e[EN_POS_PRON_OBJ] = 920;
            return;
        case EN_C_PRO_OBJ:
        case EN_C_REFL:
            e[EN_POS_PRON_OBJ] = 1000;
            return;
        case EN_C_POSS_PRO:
            e[EN_POS_PRON_OBJ] = 820;
            e[EN_POS_NOUN_SG] = 650;
            return;
        case EN_C_DEM:
            if (key_is(s, n, "this")) {
                e[EN_POS_DET] = 880;
                e[EN_POS_PRON_SUBJ_SG] = 680;
                e[EN_POS_PRON_OBJ] = 560;
            } else {
                e[EN_POS_QUANT_PL] = 880;
                e[EN_POS_PRON_SUBJ_PL] = 680;
                e[EN_POS_PRON_OBJ] = 560;
            }
            return;
        case EN_C_WH:
            if (key_is(s, n, "whose")) {
                e[EN_POS_DET] = 960;
            } else {
                e[EN_POS_REL_SUB] = 940;
                if (key_is(s, n, "what") || key_is(s, n, "which"))
                    e[EN_POS_DET] = 720;
            }
            return;
        case EN_C_QUANT:
            if (IN_TBL(s, n, tbl_quant_pl)) {
                e[EN_POS_QUANT_PL] = 840;
                e[EN_POS_DET] = 680;
                e[EN_POS_PRON_SUBJ_PL] = 560;
                e[EN_POS_PRON_OBJ] = 460;
                if (key_is(s, n, "more") || key_is(s, n, "most"))
                    e[EN_POS_ADV] = 760;
            } else {
                e[EN_POS_DET] = 860;
                e[EN_POS_PRON_SUBJ_SG] = 480;
                if (key_is(s, n, "less") || key_is(s, n, "least") ||
                    key_is(s, n, "much") || key_is(s, n, "little") || key_is(s, n, "enough")) {
                    e[EN_POS_ADV] = 720;
                    e[EN_POS_ADJ] = 620;
                }
            }
            return;
        case EN_C_THERE:
            e[EN_POS_ADV] = 900;
            e[EN_POS_PRON_SUBJ_SG] = 700;
            return;
        case EN_C_NOT:
            e[EN_POS_NEG] = 1000;
            return;
        case EN_C_LIGHT:
            emit_light(s, n, e);
            return;
        default:
            break;
        }
    }

    /* Indefinite singular pronouns, numerals, and core adverbs. */
    if (IN_TBL(s, n, tbl_indef_sg)) {
        set_all(e, -1600);
        e[EN_POS_PRON_SUBJ_SG] = 960;
        e[EN_POS_PRON_OBJ] = 820;
        return;
    }
    if (key_is(s, n, "one")) {
        set_all(e, -1600);
        e[EN_POS_NUM] = 900;
        e[EN_POS_DET] = 820;
        e[EN_POS_PRON_SUBJ_SG] = 600;
        e[EN_POS_PRON_OBJ] = 520;
        return;
    }
    if (IN_TBL(s, n, tbl_num_pl)) {
        set_all(e, -1600);
        e[EN_POS_NUM] = 920;
        e[EN_POS_QUANT_PL] = 840;
        return;
    }
    if (IN_TBL(s, n, tbl_ordinal)) {
        set_all(e, -1400);
        e[EN_POS_ADJ] = 860;
        e[EN_POS_NUM] = 780;
        if (key_is(s, n, "first") || key_is(s, n, "last") || key_is(s, n, "next"))
            e[EN_POS_ADV] = 600;
        if (key_is(s, n, "second") || key_is(s, n, "last"))
            e[EN_POS_NOUN_SG] = 480;
        return;
    }

    /* Open-class scoring: start with low baseline and elevate supported tags. */
    set_all(e, -1400);
    vkind = lookup_verb_table(d, s, n, &has_vt);

    /* Explicit adverbs and -ly adverbs. */
    if (IN_TBL(s, n, tbl_deg_adv))
        raise_score(&e[EN_POS_ADV], 940);
    if (IN_TBL(s, n, tbl_adv_common))
        raise_score(&e[EN_POS_ADV], 900);
    if (n >= 5 && key_ends(s, n, "ly") && !IN_TBL(s, n, tbl_ly_non_adv))
        raise_score(&e[EN_POS_ADV], 880);
    if (IN_TBL(s, n, tbl_ly_adj))
        raise_score(&e[EN_POS_ADJ], 820);
    if (key_is(s, n, "home")) {
        raise_score(&e[EN_POS_NOUN_SG], 760);
        raise_score(&e[EN_POS_ADV], 760);
    }

    /* Special segmental / irregular homograph lexemes with crisp POS constraints. */
    if (key_is(s, n, "dove")) {
        e[EN_POS_NOUN_SG] = 720;
        e[EN_POS_VERB_PAST] = 740;
        return;
    }
    if (key_is(s, n, "wound")) {
        e[EN_POS_NOUN_SG] = 720;
        e[EN_POS_VERB_BASE] = 620;
        e[EN_POS_VERB_PAST] = 740;
        e[EN_POS_VERB_PART] = 740;
        return;
    }
    if (key_is(s, n, "moped")) {
        e[EN_POS_NOUN_SG] = 720;
        e[EN_POS_VERB_PAST] = 720;
        e[EN_POS_VERB_PART] = 700;
        return;
    }
    if (key_is(s, n, "read") || key_is(s, n, "reread") || key_is(s, n, "misread")) {
        e[EN_POS_VERB_BASE] = 740;
        e[EN_POS_VERB_PAST] = 740;
        e[EN_POS_VERB_PART] = 740;
        if (key_is(s, n, "read"))
            e[EN_POS_NOUN_SG] = 480;
        return;
    }
    if (key_is(s, n, "upset")) {
        e[EN_POS_NOUN_SG] = 700;
        e[EN_POS_ADJ] = 720;
        e[EN_POS_VERB_BASE] = 720;
        e[EN_POS_VERB_PAST] = 720;
        e[EN_POS_VERB_PART] = 720;
        return;
    }
    if (key_is(s, n, "complex") || key_is(s, n, "minute") || key_is(s, n, "invalid") ||
        key_is(s, n, "content")) {
        e[EN_POS_NOUN_SG] = 720;
        e[EN_POS_ADJ] = 740;
        if (key_is(s, n, "content"))
            e[EN_POS_VERB_BASE] = 640;
        return;
    }
    if (key_is(s, n, "polish")) {
        e[EN_POS_VERB_BASE] = w->cap && idx > 0 ? 100 : 720;
        e[EN_POS_NOUN_SG] = 680;
        e[EN_POS_ADJ] = w->cap ? 820 : 300;
        e[EN_POS_PROPER_SG] = w->cap ? 800 : -1200;
        return;
    }
    if (IN_TBL(s, n, tbl_ed_always_adj)) {
        e[EN_POS_ADJ] = 880;
        return;
    }
    if (IN_TBL(s, n, tbl_ed_alternating)) {
        e[EN_POS_ADJ] = 720;
        e[EN_POS_VERB_PAST] = 720;
        e[EN_POS_VERB_PART] = 720;
        return;
    }

    /* Irregular past / participle / invariable verbs and irregular plurals. */
    if (IN_TBL(s, n, tbl_irreg_past))
        raise_score(&e[EN_POS_VERB_PAST], 940);
    if (IN_TBL(s, n, tbl_irreg_part))
        raise_score(&e[EN_POS_VERB_PART], 880);
    if (IN_TBL(s, n, tbl_invar_verb)) {
        raise_score(&e[EN_POS_VERB_BASE], 740);
        raise_score(&e[EN_POS_VERB_PAST], 720);
        raise_score(&e[EN_POS_VERB_PART], 720);
    }
    if (IN_TBL(s, n, tbl_irreg_pl))
        raise_score(&e[EN_POS_NOUN_PL], 940);
    if (key_is(s, n, "data") || key_is(s, n, "media")) {
        raise_score(&e[EN_POS_NOUN_SG], 880);
        raise_score(&e[EN_POS_NOUN_PL], 760);
    }

    /* Common adjectives and adjective heteronyms. */
    if (IN_TBL(s, n, tbl_adj_common))
        raise_score(&e[EN_POS_ADJ], 840);
    if (IN_TBL(s, n, tbl_adj_heteronym))
        raise_score(&e[EN_POS_ADJ], 720);
    if (is_strong_adj_suffix(s, n))
        raise_score(&e[EN_POS_ADJ], 840);
    else if (is_adj_suffix(s, n))
        raise_score(&e[EN_POS_ADJ], IN_TBL(s, n, tbl_adj_suf_noun) ? 620 : 820);

    /* Inflectional morphology: -ing, -ed, -s. */
    if (n >= 5 && key_ends(s, n, "ing") && !IN_TBL(s, n, tbl_not_ing)) {
        raise_score(&e[EN_POS_VERB_ING], 800);
        raise_score(&e[EN_POS_ADJ], 620);
        raise_score(&e[EN_POS_NOUN_SG], IN_TBL(s, n, tbl_ing_noun) ? 760 : 540);
    } else if (n >= 4 && key_ends(s, n, "ed") && !IN_TBL(s, n, tbl_not_ed)) {
        raise_score(&e[EN_POS_VERB_PAST], 820);
        raise_score(&e[EN_POS_VERB_PART], 800);
        raise_score(&e[EN_POS_ADJ], 520);
    }

    /* Derivational noun suffixes. */
    if (is_noun_suffix(s, n))
        raise_score(&e[EN_POS_NOUN_SG], 780);
    if (is_noun_pl_suffix(s, n))
        raise_score(&e[EN_POS_NOUN_PL], 800);

    /* Combine OEWN table/verbs signal with singular/plural -s and capitalization. */
    if (vkind == 1) {
        /* Pure verb in OEWN (note: table/verbs does not record adjectives, so ADJ stays open). */
        if (n >= 4 && key_ends(s, n, "ed") && !IN_TBL(s, n, tbl_not_ed)) {
            raise_score(&e[EN_POS_VERB_PAST], 860);
            raise_score(&e[EN_POS_VERB_PART], 840);
            raise_score(&e[EN_POS_ADJ], 600);
        } else if (n >= 5 && key_ends(s, n, "ing") && !IN_TBL(s, n, tbl_not_ing)) {
            raise_score(&e[EN_POS_VERB_ING], 860);
            raise_score(&e[EN_POS_ADJ], 560);
            raise_score(&e[EN_POS_NOUN_SG], 460);
        } else if (looks_plural_s(s, n)) {
            raise_score(&e[EN_POS_VERB_3SG], 900);
            raise_score(&e[EN_POS_NOUN_PL], 250);
        } else {
            raise_score(&e[EN_POS_VERB_BASE], 860);
            if (e[EN_POS_ADJ] < 0)
                raise_score(&e[EN_POS_NOUN_SG], 220);
        }
    } else if (vkind == 2) {
        /* Verb-noun in OEWN. */
        if (looks_plural_s(s, n)) {
            raise_score(&e[EN_POS_VERB_3SG], 700);
            raise_score(&e[EN_POS_NOUN_PL], 700);
            if (w->cap)
                raise_score(&e[EN_POS_PROPER_SG], idx > 0 ? 740 : 420);
        } else if (n >= 4 && key_ends(s, n, "ed") && !IN_TBL(s, n, tbl_not_ed)) {
            raise_score(&e[EN_POS_VERB_PAST], 760);
            raise_score(&e[EN_POS_VERB_PART], 760);
            raise_score(&e[EN_POS_ADJ], 620);
            raise_score(&e[EN_POS_NOUN_SG], 420);
        } else if (n >= 5 && key_ends(s, n, "ing") && !IN_TBL(s, n, tbl_not_ing)) {
            raise_score(&e[EN_POS_VERB_ING], 760);
            raise_score(&e[EN_POS_NOUN_SG], 680);
            raise_score(&e[EN_POS_ADJ], 600);
        } else {
            raise_score(&e[EN_POS_VERB_BASE], 700);
            raise_score(&e[EN_POS_NOUN_SG], 700);
            if (e[EN_POS_ADJ] < 400)
                raise_score(&e[EN_POS_ADJ], 380);
            if (w->cap && idx > 0)
                raise_score(&e[EN_POS_PROPER_SG], 760);
        }
    } else {
        /* Not in table/verbs (or table/verbs absent: graceful degradation). */
        if (is_singular_s_ending(s, n)) {
            if (w->cap)
                raise_score(&e[EN_POS_PROPER_SG], 860);
            raise_score(&e[EN_POS_NOUN_SG], 780);
            if (!has_vt)
                raise_score(&e[EN_POS_VERB_BASE], 300);
        } else if (looks_plural_s(s, n)) {
            raise_score(&e[EN_POS_NOUN_PL], 800);
            if (w->cap)
                raise_score(&e[EN_POS_PROPER_SG], idx > 0 ? 780 : 420);
            if (!has_vt)
                raise_score(&e[EN_POS_VERB_3SG], 620);
        } else {
            if (e[EN_POS_ADV] < 800 && e[EN_POS_VERB_PAST] < 800) {
                int16_t n_sc = 760;
                if (is_strong_adj_suffix(s, n) && !is_noun_suffix(s, n))
                    n_sc = 520;
                else if (is_adj_suffix(s, n) && !is_noun_suffix(s, n) &&
                         !IN_TBL(s, n, tbl_adj_suf_noun))
                    n_sc = 640;
                raise_score(&e[EN_POS_NOUN_SG], n_sc);
                if (w->cap)
                    raise_score(&e[EN_POS_PROPER_SG], idx > 0 ? 840 : 460);
                if (e[EN_POS_ADJ] < 500)
                    raise_score(&e[EN_POS_ADJ], 480);
            }
            if (!has_vt && e[EN_POS_ADV] < 800)
                raise_score(&e[EN_POS_VERB_BASE], 580);
        }
    }

    /* Singular proper names ending in -s (e.g. Charles, James, Wales, Athens): prefer PROPER_SG. */
    if (w->cap && IN_TBL(s, n, tbl_sg_s_word)) {
        e[EN_POS_PROPER_SG] = 920;
        if (e[EN_POS_NOUN_PL] > 200)
            e[EN_POS_NOUN_PL] = 200;
    }
}

/* ---- transition model (quirk-1985 phrase structure & agreement) ----------------------------- */

static int16_t start_score(int t)
{
    static const int16_t S[EN_POS_N] = {
        /* NOUN_SG   */  420, /* NOUN_PL   */  560, /* PROPER_SG */  620,
        /* VERB_BASE */  260, /* VERB_3SG  */ -900, /* VERB_PAST */ -800,
        /* VERB_PART */ -700, /* VERB_ING  */  340,
        /* ADJ       */  460, /* ADV       */  540, /* DET       */  720,
        /* QUANT_PL  */  640, /* PREP      */  520, /* TO        */  560,
        /* PART      */ -400,
        /* PRO_SG    */  720, /* PRO_PL    */  720, /* PRO_OBJ   */ -600,
        /* AUX_BE    */  560, /* AUX_HAVE  */  520, /* AUX_DO    */  620,
        /* MODAL     */  620, /* CONJ      */  480, /* REL_SUB   */  560,
        /* NUM       */  580, /* NEG       */  240
    };
    return S[t];
}

static int16_t end_score(int t)
{
    static const int16_t E[EN_POS_N] = {
        /* NOUN_SG   */  580, /* NOUN_PL   */  560, /* PROPER_SG */  560,
        /* VERB_BASE */  360, /* VERB_3SG  */  300, /* VERB_PAST */  480,
        /* VERB_PART */  440, /* VERB_ING  */  380,
        /* ADJ       */  400, /* ADV       */  480, /* DET       */ -950,
        /* QUANT_PL  */  120, /* PREP      */  160, /* TO        */ -450,
        /* PART      */  460,
        /* PRO_SG    */ -300, /* PRO_PL    */ -300, /* PRO_OBJ   */  560,
        /* AUX_BE    */  160, /* AUX_HAVE  */  120, /* AUX_DO    */  180,
        /* MODAL     */ -200, /* CONJ      */ -950, /* REL_SUB   */ -650,
        /* NUM       */  420, /* NEG       */  140
    };
    return E[t];
}

/* Phrase-internal bigram transition score from `prev` to `curr`. */
static int16_t trans_score(int prev, int curr)
{
    switch (prev) {
    case EN_POS_DET:
        switch (curr) {
        case EN_POS_NOUN_SG:      return  700;
        case EN_POS_ADJ:          return  640;
        case EN_POS_NOUN_PL:      return  520;
        case EN_POS_PROPER_SG:    return  420;
        case EN_POS_NUM:          return  420;
        case EN_POS_ADV:          return  320;
        case EN_POS_VERB_ING:     return  260;
        case EN_POS_QUANT_PL:     return  120;
        default:                  return -1150;
        }
    case EN_POS_QUANT_PL:
        switch (curr) {
        case EN_POS_NOUN_PL:      return  720;
        case EN_POS_ADJ:          return  620;
        case EN_POS_NOUN_SG:      return  420;
        case EN_POS_DET:          return  360;
        case EN_POS_PREP:         return  380;
        case EN_POS_VERB_BASE:    return  340;
        case EN_POS_VERB_PAST:    return  300;
        case EN_POS_AUX_BE:       return  340;
        case EN_POS_AUX_HAVE:     return  320;
        case EN_POS_MODAL:        return  320;
        case EN_POS_ADV:          return  220;
        case EN_POS_NUM:          return  360;
        case EN_POS_VERB_3SG:     return -1100;
        default:                  return -750;
        }
    case EN_POS_NUM:
        switch (curr) {
        case EN_POS_NOUN_PL:      return  700;
        case EN_POS_NOUN_SG:      return  620;
        case EN_POS_ADJ:          return  620;
        case EN_POS_NUM:          return  520;
        case EN_POS_PREP:         return  360;
        case EN_POS_VERB_BASE:    return  180;
        case EN_POS_VERB_PAST:    return  220;
        case EN_POS_ADV:          return  200;
        case EN_POS_CONJ_COORD:   return  260;
        case EN_POS_VERB_3SG:     return -1050;
        default:                  return -750;
        }
    case EN_POS_ADJ:
        switch (curr) {
        case EN_POS_NOUN_SG:      return  700;
        case EN_POS_NOUN_PL:      return  700;
        case EN_POS_ADJ:          return  420;
        case EN_POS_PROPER_SG:    return  380;
        case EN_POS_PREP:         return  380;
        case EN_POS_TO:           return  340;
        case EN_POS_CONJ_COORD:   return  340;
        case EN_POS_ADV:          return  260;
        case EN_POS_REL_SUB:      return  260;
        case EN_POS_PART:         return  160;
        case EN_POS_VERB_ING:     return  200;
        default:                  return -1050;
        }
    case EN_POS_NOUN_SG:
        switch (curr) {
        case EN_POS_VERB_3SG:     return  640;
        case EN_POS_VERB_PAST:    return  640;
        case EN_POS_AUX_BE:       return  600;
        case EN_POS_AUX_HAVE:     return  580;
        case EN_POS_MODAL:        return  600;
        case EN_POS_AUX_DO:       return  520;
        case EN_POS_NOUN_SG:      return  560;
        case EN_POS_NOUN_PL:      return  520;
        case EN_POS_PREP:         return  480;
        case EN_POS_TO:           return  420;
        case EN_POS_REL_SUB:      return  480;
        case EN_POS_CONJ_COORD:   return  420;
        case EN_POS_ADV:          return  360;
        case EN_POS_PART:         return  320;
        case EN_POS_VERB_ING:     return  260;
        case EN_POS_PRON_SUBJ_SG: return  260;  /* reduced relative: "novel he wrote" */
        case EN_POS_PRON_SUBJ_PL: return  260;
        case EN_POS_PROPER_SG:    return  220;
        case EN_POS_ADJ:          return -320;
        case EN_POS_VERB_BASE:    return -950;  /* sg subject disagrees with bare verb */
        default:                  return -550;
        }
    case EN_POS_PROPER_SG:
        switch (curr) {
        case EN_POS_PROPER_SG:    return  640;
        case EN_POS_VERB_3SG:     return  680;
        case EN_POS_VERB_PAST:    return  680;
        case EN_POS_AUX_BE:       return  620;
        case EN_POS_AUX_HAVE:     return  600;
        case EN_POS_MODAL:        return  620;
        case EN_POS_AUX_DO:       return  540;
        case EN_POS_NOUN_SG:      return  520;
        case EN_POS_NOUN_PL:      return  480;
        case EN_POS_PREP:         return  460;
        case EN_POS_TO:           return  400;
        case EN_POS_REL_SUB:      return  460;
        case EN_POS_CONJ_COORD:   return  420;
        case EN_POS_ADV:          return  380;
        case EN_POS_PART:         return  260;
        case EN_POS_VERB_BASE:    return -900;
        default:                  return -550;
        }
    case EN_POS_NOUN_PL:
        switch (curr) {
        case EN_POS_VERB_BASE:    return  680;
        case EN_POS_VERB_PAST:    return  640;
        case EN_POS_AUX_BE:       return  600;
        case EN_POS_AUX_HAVE:     return  600;
        case EN_POS_MODAL:        return  600;
        case EN_POS_AUX_DO:       return  540;
        case EN_POS_PREP:         return  480;
        case EN_POS_TO:           return  420;
        case EN_POS_REL_SUB:      return  480;
        case EN_POS_CONJ_COORD:   return  420;
        case EN_POS_ADV:          return  400;
        case EN_POS_NOUN_SG:      return  280;  /* "sports complex", "news digest" */
        case EN_POS_PART:         return  260;
        case EN_POS_VERB_ING:     return  260;
        case EN_POS_PRON_SUBJ_SG: return  240;
        case EN_POS_PRON_SUBJ_PL: return  240;
        case EN_POS_ADJ:          return -380;
        case EN_POS_VERB_3SG:     return -950;  /* pl subject disagrees with 3sg verb */
        default:                  return -550;
        }
    case EN_POS_PRON_SUBJ_SG:
        switch (curr) {
        case EN_POS_VERB_3SG:     return  820;
        case EN_POS_VERB_PAST:    return  820;
        case EN_POS_AUX_BE:       return  780;
        case EN_POS_AUX_HAVE:     return  780;
        case EN_POS_MODAL:        return  800;
        case EN_POS_AUX_DO:       return  720;
        case EN_POS_ADV:          return  560;
        case EN_POS_CONJ_COORD:   return  260;
        case EN_POS_VERB_BASE:    return -1050;
        default:                  return -950;
        }
    case EN_POS_PRON_SUBJ_PL:
        switch (curr) {
        case EN_POS_VERB_BASE:    return  840;
        case EN_POS_VERB_PAST:    return  760;
        case EN_POS_AUX_BE:       return  780;
        case EN_POS_AUX_HAVE:     return  780;
        case EN_POS_MODAL:        return  800;
        case EN_POS_AUX_DO:       return  720;
        case EN_POS_ADV:          return  560;
        case EN_POS_CONJ_COORD:   return  260;
        case EN_POS_VERB_3SG:     return -1050;
        default:                  return -950;
        }
    case EN_POS_PRON_OBJ:
        switch (curr) {
        case EN_POS_PREP:         return  540;
        case EN_POS_TO:           return  500;
        case EN_POS_ADV:          return  460;
        case EN_POS_PART:         return  460;
        case EN_POS_CONJ_COORD:   return  420;
        case EN_POS_REL_SUB:      return  380;
        case EN_POS_DET:          return  260;  /* ditransitive: "gave him a book" */
        case EN_POS_ADJ:          return  240;
        case EN_POS_NOUN_SG:      return  180;
        case EN_POS_NOUN_PL:      return  180;
        case EN_POS_VERB_BASE:    return  120;  /* bare inf after causative: "let him read" */
        case EN_POS_VERB_ING:     return  220;
        default:                  return -650;
        }
    case EN_POS_MODAL:
    case EN_POS_AUX_DO:
        switch (curr) {
        case EN_POS_VERB_BASE:    return  960;
        case EN_POS_NEG:          return  780;
        case EN_POS_ADV:          return  680;
        case EN_POS_AUX_BE:       return  680;
        case EN_POS_AUX_HAVE:     return  660;
        case EN_POS_PRON_SUBJ_SG: return  480;  /* inverted question: "Does she..." */
        case EN_POS_PRON_SUBJ_PL: return  480;  /* "Will you..." */
        case EN_POS_DET:          return  420;  /* "Did the city..." */
        case EN_POS_PROPER_SG:    return  420;
        case EN_POS_NOUN_PL:      return  300;
        default:                  return -1050;
        }
    case EN_POS_AUX_HAVE:
        switch (curr) {
        case EN_POS_VERB_PART:    return  920;
        case EN_POS_AUX_BE:       return  720;  /* "have been" */
        case EN_POS_NEG:          return  680;
        case EN_POS_ADV:          return  640;
        case EN_POS_DET:          return  660;  /* main verb "has a", "had the" */
        case EN_POS_TO:           return  620;  /* "have to" */
        case EN_POS_ADJ:          return  480;
        case EN_POS_NOUN_SG:      return  480;
        case EN_POS_NOUN_PL:      return  480;
        case EN_POS_QUANT_PL:     return  480;
        case EN_POS_NUM:          return  480;
        case EN_POS_PRON_OBJ:     return  480;
        case EN_POS_PRON_SUBJ_SG: return  420;  /* inverted: "Has she read?" */
        case EN_POS_PRON_SUBJ_PL: return  420;
        case EN_POS_VERB_BASE:    return -950;
        case EN_POS_VERB_3SG:     return -1050;
        default:                  return -700;
        }
    case EN_POS_AUX_BE:
        switch (curr) {
        case EN_POS_ADJ:          return  820;
        case EN_POS_VERB_PART:    return  820;
        case EN_POS_VERB_ING:     return  820;
        case EN_POS_DET:          return  760;
        case EN_POS_ADV:          return  720;
        case EN_POS_NEG:          return  760;
        case EN_POS_PREP:         return  620;
        case EN_POS_NOUN_SG:      return  500;
        case EN_POS_NOUN_PL:      return  500;
        case EN_POS_PROPER_SG:    return  520;
        case EN_POS_TO:           return  520;
        case EN_POS_NUM:          return  500;
        case EN_POS_QUANT_PL:     return  500;
        case EN_POS_PRON_SUBJ_SG: return  360;  /* inverted: "Is she..." */
        case EN_POS_PRON_SUBJ_PL: return  360;
        case EN_POS_PART:         return  420;
        default:                  return -1050;
        }
    case EN_POS_NEG:
        switch (curr) {
        case EN_POS_VERB_BASE:    return  680;
        case EN_POS_ADJ:          return  660;
        case EN_POS_VERB_PART:    return  660;
        case EN_POS_VERB_ING:     return  600;
        case EN_POS_TO:           return  720;
        case EN_POS_ADV:          return  560;
        case EN_POS_DET:          return  540;
        case EN_POS_PREP:         return  380;
        case EN_POS_AUX_BE:       return  460;
        case EN_POS_AUX_HAVE:     return  460;
        default:                  return -650;
        }
    case EN_POS_TO:
        switch (curr) {
        case EN_POS_VERB_BASE:    return  900;
        case EN_POS_DET:          return  740;
        case EN_POS_PRON_OBJ:     return  720;
        case EN_POS_AUX_BE:       return  680;
        case EN_POS_AUX_HAVE:     return  640;
        case EN_POS_ADJ:          return  520;
        case EN_POS_NOUN_SG:      return  480;
        case EN_POS_NOUN_PL:      return  480;
        case EN_POS_PROPER_SG:    return  540;
        case EN_POS_ADV:          return  460;  /* split infinitive: "to quickly record" */
        case EN_POS_NUM:          return  460;
        case EN_POS_QUANT_PL:     return  460;
        default:                  return -1050;
        }
    case EN_POS_PREP:
        switch (curr) {
        case EN_POS_DET:          return  820;
        case EN_POS_PRON_OBJ:     return  760;
        case EN_POS_ADJ:          return  680;
        case EN_POS_NOUN_SG:      return  660;
        case EN_POS_NOUN_PL:      return  660;
        case EN_POS_PROPER_SG:    return  680;
        case EN_POS_NUM:          return  640;
        case EN_POS_QUANT_PL:     return  640;
        case EN_POS_VERB_ING:     return  620;
        case EN_POS_REL_SUB:      return  440;  /* "at who called" */
        case EN_POS_ADV:          return  320;
        default:                  return -1050;
        }
    case EN_POS_PART:
        switch (curr) {
        case EN_POS_DET:          return  640;
        case EN_POS_PREP:         return  520;
        case EN_POS_ADV:          return  460;
        case EN_POS_CONJ_COORD:   return  420;
        case EN_POS_TO:           return  420;
        case EN_POS_PRON_OBJ:     return  460;
        case EN_POS_NOUN_SG:      return  360;
        case EN_POS_NOUN_PL:      return  360;
        case EN_POS_ADJ:          return  320;
        default:                  return -550;
        }
    case EN_POS_VERB_BASE:
    case EN_POS_VERB_3SG:
    case EN_POS_VERB_PAST:
    case EN_POS_VERB_PART:
    case EN_POS_VERB_ING:
        switch (curr) {
        case EN_POS_DET:          return  720;
        case EN_POS_PRON_OBJ:     return  720;
        case EN_POS_PART:         return  680;
        case EN_POS_PREP:         return  640;
        case EN_POS_TO:           return  600;
        case EN_POS_NOUN_SG:      return  600;
        case EN_POS_NOUN_PL:      return  600;
        case EN_POS_PROPER_SG:    return  600;
        case EN_POS_ADJ:          return  560;
        case EN_POS_ADV:          return  560;
        case EN_POS_NUM:          return  560;
        case EN_POS_QUANT_PL:     return  560;
        case EN_POS_REL_SUB:      return  520;
        case EN_POS_CONJ_COORD:   return  480;
        case EN_POS_VERB_ING:     return  380;
        case EN_POS_PRON_SUBJ_SG: return  260;  /* that-deletion: "suspect he..." */
        case EN_POS_PRON_SUBJ_PL: return  260;
        case EN_POS_NEG:          return  220;
        case EN_POS_MODAL:        return -180;  /* relative-clause boundary: "that conflict must" */
        case EN_POS_AUX_BE:       return -180;  /* "that she read was long" */
        case EN_POS_AUX_HAVE:     return -180;
        case EN_POS_AUX_DO:       return -180;
        default:                  return -900;
        }
    case EN_POS_ADV:
        switch (curr) {
        case EN_POS_ADJ:          return  680;
        case EN_POS_VERB_BASE:    return  620;
        case EN_POS_VERB_PAST:    return  620;
        case EN_POS_VERB_PART:    return  620;
        case EN_POS_VERB_3SG:     return  560;
        case EN_POS_VERB_ING:     return  520;
        case EN_POS_ADV:          return  460;
        case EN_POS_PREP:         return  420;
        case EN_POS_TO:           return  420;
        case EN_POS_DET:          return  380;
        case EN_POS_NUM:          return  420;
        case EN_POS_QUANT_PL:     return  420;
        case EN_POS_PRON_SUBJ_SG: return  360;
        case EN_POS_PRON_SUBJ_PL: return  360;
        case EN_POS_AUX_BE:       return  420;
        case EN_POS_AUX_HAVE:     return  420;
        case EN_POS_MODAL:        return  420;
        case EN_POS_CONJ_COORD:   return  380;
        case EN_POS_PART:         return  320;
        case EN_POS_NOUN_SG:      return  140;
        case EN_POS_NOUN_PL:      return  140;
        default:                  return -450;
        }
    case EN_POS_CONJ_COORD:
        switch (curr) {
        case EN_POS_DET:          return  560;
        case EN_POS_PRON_SUBJ_SG: return  520;
        case EN_POS_PRON_SUBJ_PL: return  520;
        case EN_POS_NOUN_SG:      return  500;
        case EN_POS_NOUN_PL:      return  500;
        case EN_POS_PROPER_SG:    return  500;
        case EN_POS_VERB_BASE:    return  540;
        case EN_POS_VERB_3SG:     return  500;
        case EN_POS_VERB_PAST:    return  500;
        case EN_POS_VERB_PART:    return  480;
        case EN_POS_VERB_ING:     return  460;
        case EN_POS_ADJ:          return  520;
        case EN_POS_ADV:          return  480;
        case EN_POS_PREP:         return  440;
        case EN_POS_NUM:          return  460;
        case EN_POS_QUANT_PL:     return  460;
        case EN_POS_AUX_BE:       return  440;
        case EN_POS_MODAL:        return  440;
        default:                  return -650;
        }
    case EN_POS_REL_SUB:
        switch (curr) {
        case EN_POS_PRON_SUBJ_SG: return  680;
        case EN_POS_PRON_SUBJ_PL: return  680;
        case EN_POS_DET:          return  640;
        case EN_POS_PROPER_SG:    return  600;
        case EN_POS_NOUN_SG:      return  540;
        case EN_POS_NOUN_PL:      return  560;
        case EN_POS_VERB_BASE:    return  580;
        case EN_POS_VERB_3SG:     return  600;
        case EN_POS_VERB_PAST:    return  600;
        case EN_POS_AUX_BE:       return  580;
        case EN_POS_AUX_HAVE:     return  540;
        case EN_POS_AUX_DO:       return  580;
        case EN_POS_MODAL:        return  580;
        case EN_POS_ADV:          return  480;
        case EN_POS_ADJ:          return  440;
        case EN_POS_TO:           return  340;
        default:                  return -650;
        }
    default:
        return 0;
    }
}

/* ---- clause-level structural pre-signals (added to emit before Viterbi) --------------------- */

static bool can_be_base_verb(const int16_t e[EN_POS_N]) { return e[EN_POS_VERB_BASE] > 0; }
static bool can_be_part_verb(const int16_t e[EN_POS_N]) { return e[EN_POS_VERB_PART] > 0; }
static bool can_be_any_verb(const int16_t e[EN_POS_N])
{
    return e[EN_POS_VERB_BASE] > 0 || e[EN_POS_VERB_3SG] > 0 ||
           e[EN_POS_VERB_PAST] > 0 || e[EN_POS_VERB_PART] > 0;
}

static bool is_clause_start(const en_pos_word *w, uint32_t i)
{
    return i == 0 || w[i].pbreak != 0;
}

static bool is_clear_verb_later(const en_pos_word *w, int16_t emit[][EN_POS_N],
                                uint32_t from, uint32_t nw)
{
    for (uint32_t j = from; j < nw; j++) {
        if (w[j].pbreak != 0)
            break;
        /* Infinitive "to <verb>" is not a finite main verb of the clause ("Use Python to parse it"). */
        if (j > from && emit[j - 1][EN_POS_TO] > 700)
            continue;
        if (emit[j][EN_POS_AUX_BE] > 700 || emit[j][EN_POS_AUX_HAVE] > 700 ||
            emit[j][EN_POS_AUX_DO] > 700 || emit[j][EN_POS_MODAL] > 700)
            return true;
        if ((emit[j][EN_POS_VERB_PAST] > 700 && emit[j][EN_POS_NOUN_SG] < 0 && emit[j][EN_POS_ADJ] < 650) ||
            (emit[j][EN_POS_VERB_3SG] > 700 && emit[j][EN_POS_NOUN_PL] < 400) ||
            (emit[j][EN_POS_VERB_BASE] > 750 && emit[j][EN_POS_NOUN_SG] < 400 && emit[j][EN_POS_ADJ] < 650))
            return true;
    }
    return false;
}

/* Apply bounded structural pre-signals (quirk-1985 chs. 3, 10, 11, 16, 17). */
static void apply_structural_signals(const en_pos_word *w, uint32_t nw, int16_t emit[][EN_POS_N])
{
    for (uint32_t i = 0; i < nw; i++) {
        /* S1. Inverted subject-aux question ("Did the city permit construction?", "Will you present...?"). */
        bool at_q = is_clause_start(w, i) ||
                    (i > 0 && is_clause_start(w, i - 1) && emit[i - 1][EN_POS_REL_SUB] > 700);
        if (at_q && (emit[i][EN_POS_AUX_DO] > 700 || emit[i][EN_POS_MODAL] > 700)) {
            uint32_t lim = i + 7 < nw ? i + 7 : nw;
            for (uint32_t j = i + 1; j < lim; j++) {
                if (w[j].pbreak != 0)
                    break;
                if (j == i + 1 && emit[j][EN_POS_NEG] > 700)
                    continue;
                /* A word right after a determiner/quantifier/numeral is inside the subject NP
                   ("When will [the team] present..."), not the main verb. */
                if (j > i + 1 && (emit[j - 1][EN_POS_DET] > 700 || emit[j - 1][EN_POS_QUANT_PL] > 700 ||
                                  emit[j - 1][EN_POS_NUM] > 700))
                    continue;
                if (j > i + 1 && can_be_base_verb(emit[j]) &&
                    emit[j][EN_POS_DET] < 0 && emit[j][EN_POS_PREP] < 0 &&
                    emit[j][EN_POS_PRON_SUBJ_SG] < 0 && emit[j][EN_POS_PRON_SUBJ_PL] < 0) {
                    emit[j][EN_POS_VERB_BASE] += 1350;
                    emit[j][EN_POS_VERB_PAST] -= 650;
                    emit[j][EN_POS_NOUN_SG] -= 650;
                    break;
                }
                if (emit[j][EN_POS_PREP] > 700 || emit[j][EN_POS_CONJ_COORD] > 700)
                    break;
            }
        } else if (at_q && emit[i][EN_POS_AUX_HAVE] > 700 && i + 2 < nw &&
                   (emit[i + 1][EN_POS_PRON_SUBJ_SG] > 700 || emit[i + 1][EN_POS_PRON_SUBJ_PL] > 700 ||
                    emit[i + 1][EN_POS_DET] > 700 || emit[i + 1][EN_POS_PROPER_SG] > 700)) {
            uint32_t lim = i + 6 < nw ? i + 6 : nw;
            for (uint32_t j = i + 2; j < lim; j++) {
                if (w[j].pbreak != 0)
                    break;
                if (emit[j - 1][EN_POS_DET] > 700 || emit[j - 1][EN_POS_QUANT_PL] > 700 ||
                    emit[j - 1][EN_POS_NUM] > 700)
                    continue;
                if (can_be_part_verb(emit[j]) && emit[j][EN_POS_DET] < 0 && emit[j][EN_POS_PREP] < 0) {
                    emit[j][EN_POS_VERB_PART] += 1500;
                    emit[j][EN_POS_VERB_PAST] -= 650;
                    emit[j][EN_POS_VERB_BASE] -= 650;
                    break;
                }
            }
        }

        /* S2. Aux/modal/copula chains skipping over NEG ("not") and up to 2 adverbs. */
        if (emit[i][EN_POS_MODAL] > 700 || emit[i][EN_POS_AUX_DO] > 700) {
            uint32_t j = i + 1;
            uint32_t skipped = 0;
            while (j < nw && w[j].pbreak == 0 && skipped < 2 &&
                   (emit[j][EN_POS_NEG] > 700 || emit[j][EN_POS_ADV] > 700)) {
                j++;
                skipped++;
            }
            if (skipped > 0 && j < nw && w[j].pbreak == 0 && can_be_base_verb(emit[j])) {
                emit[j][EN_POS_VERB_BASE] += 950;
                emit[j][EN_POS_VERB_PAST] -= 550;
                emit[j][EN_POS_VERB_PART] -= 550;
                emit[j][EN_POS_NOUN_SG] -= 450;
            }
        }
        if (emit[i][EN_POS_AUX_HAVE] > 700) {
            uint32_t j = i + 1;
            uint32_t skipped = 0;
            while (j < nw && w[j].pbreak == 0 && skipped < 2 &&
                   (emit[j][EN_POS_NEG] > 700 || emit[j][EN_POS_ADV] > 700)) {
                j++;
                skipped++;
            }
            if (skipped > 0 && j < nw && w[j].pbreak == 0 && can_be_part_verb(emit[j])) {
                emit[j][EN_POS_VERB_PART] += 900;
                emit[j][EN_POS_VERB_BASE] -= 450;
            }
        }
        if (emit[i][EN_POS_AUX_BE] > 700 || IN_TBL(w[i].s, w[i].n, tbl_copula)) {
            uint32_t j = i + 1;
            uint32_t skipped = 0;
            bool saw_deg = false;
            while (j < nw && w[j].pbreak == 0 && skipped < 2 &&
                   (emit[j][EN_POS_NEG] > 700 || emit[j][EN_POS_ADV] > 700)) {
                if (IN_TBL(w[j].s, w[j].n, tbl_deg_adv))
                    saw_deg = true;
                j++;
                skipped++;
            }
            if (j < nw && w[j].pbreak == 0 && emit[j][EN_POS_DET] < 0 && emit[j][EN_POS_PREP] < 0) {
                if (emit[j][EN_POS_ADJ] > 500) {
                    emit[j][EN_POS_ADJ] += saw_deg ? 850 : 520;
                    if (saw_deg)
                        emit[j][EN_POS_NOUN_SG] -= 450;
                }
                if (skipped > 0 && emit[j][EN_POS_VERB_PART] > 500 && !saw_deg)
                    emit[j][EN_POS_VERB_PART] += 520;
            }
        }

        /* Degree adverb before an adjective ("very complex", "quite appropriate", "deeply upset"). */
        if (IN_TBL(w[i].s, w[i].n, tbl_deg_adv) && i + 1 < nw && w[i + 1].pbreak == 0 &&
            emit[i + 1][EN_POS_ADJ] > 500 && emit[i + 1][EN_POS_DET] < 0) {
            emit[i + 1][EN_POS_ADJ] += 600;
            emit[i + 1][EN_POS_NOUN_SG] -= 450;
            emit[i + 1][EN_POS_VERB_BASE] -= 400;
        }

        /* "please" before a base verb ("Please record the talk", "Please elaborate on that"). */
        if (key_is(w[i].s, w[i].n, "please") && i + 1 < nw && w[i + 1].pbreak == 0 &&
            can_be_base_verb(emit[i + 1])) {
            emit[i + 1][EN_POS_VERB_BASE] += 1050;
            emit[i + 1][EN_POS_NOUN_SG] -= 500;
            emit[i + 1][EN_POS_ADJ] -= 450;
        }

        /* S3. Relative clauses: NOUN + that/who/which + VERB ("Rules that conflict must be fixed"). */
        if (i > 0 && w[i].pbreak == 0 &&
            (key_is(w[i].s, w[i].n, "that") || key_is(w[i].s, w[i].n, "who") ||
             key_is(w[i].s, w[i].n, "which"))) {
            bool prev_noun = (emit[i - 1][EN_POS_NOUN_SG] > 500 || emit[i - 1][EN_POS_NOUN_PL] > 500 ||
                              emit[i - 1][EN_POS_PROPER_SG] > 500) &&
                             emit[i - 1][EN_POS_DET] < 0 && emit[i - 1][EN_POS_PREP] < 0 &&
                             emit[i - 1][EN_POS_CONJ_COORD] < 0;
            if (prev_noun) {
                emit[i][EN_POS_REL_SUB] += 750;
                emit[i][EN_POS_DET] -= 750;
                if (i + 1 < nw && w[i + 1].pbreak == 0 && can_be_any_verb(emit[i + 1]) &&
                    emit[i + 1][EN_POS_PRON_SUBJ_SG] < 0 && emit[i + 1][EN_POS_PRON_SUBJ_PL] < 0 &&
                    emit[i + 1][EN_POS_DET] < 0) {
                    if (looks_plural_s(w[i - 1].s, w[i - 1].n)) {
                        emit[i + 1][EN_POS_VERB_BASE] += 1350;
                        emit[i + 1][EN_POS_VERB_PAST] += 750;
                        emit[i + 1][EN_POS_NOUN_SG] -= 750;
                    } else {
                        emit[i + 1][EN_POS_VERB_3SG] += 1350;
                        emit[i + 1][EN_POS_VERB_PAST] += 750;
                        emit[i + 1][EN_POS_NOUN_PL] -= 750;
                    }
                }
            }
        }
        /* Clause-initial "Who <verb>..." ("Who read the book?", "Who lives here?"). */
        if (is_clause_start(w, i) && key_is(w[i].s, w[i].n, "who") && i + 1 < nw &&
            w[i + 1].pbreak == 0 && can_be_any_verb(emit[i + 1])) {
            emit[i + 1][EN_POS_VERB_PAST] += 800;
            emit[i + 1][EN_POS_VERB_3SG] += 800;
            emit[i + 1][EN_POS_VERB_BASE] -= 400;
        }

        /* S4. Imperative opener (at clause start, or after clause-initial coord/adv). */
        {
            bool imp_pos = is_clause_start(w, i) ||
                           (i > 0 && is_clause_start(w, i - 1) &&
                            (emit[i - 1][EN_POS_CONJ_COORD] > 700 || emit[i - 1][EN_POS_ADV] > 750) &&
                            !IN_TBL(w[i - 1].s, w[i - 1].n, tbl_deg_adv));
            if (imp_pos && can_be_base_verb(emit[i]) && i + 1 < nw && w[i + 1].pbreak == 0 &&
                emit[i][EN_POS_DET] < 0 && emit[i][EN_POS_PREP] < 0 &&
                emit[i][EN_POS_AUX_BE] < 0 && emit[i][EN_POS_AUX_HAVE] < 0 &&
                emit[i][EN_POS_AUX_DO] < 0 && emit[i][EN_POS_MODAL] < 0 &&
                emit[i][EN_POS_PRON_SUBJ_SG] < 0 && emit[i][EN_POS_PRON_SUBJ_PL] < 0 &&
                emit[i][EN_POS_NUM] < 0 && emit[i][EN_POS_QUANT_PL] < 0) {
                const int16_t *nx = emit[i + 1];
                bool nx_obj = nx[EN_POS_DET] > 700 || nx[EN_POS_PRON_OBJ] > 700 ||
                              nx[EN_POS_PART] > 750;
                bool nx_prep_non_of = nx[EN_POS_PREP] > 700 && !key_is(w[i + 1].s, w[i + 1].n, "of") &&
                                      !is_clause_start(w, i);
                bool nx_cand_3sg = nx[EN_POS_VERB_3SG] > 500 &&
                                   (emit[i][EN_POS_NOUN_SG] > 500 || emit[i][EN_POS_PROPER_SG] > 500);
                bool nx_bare_np = !nx_obj && !nx_cand_3sg &&
                                  (w[i + 1].letter != 0 || nx[EN_POS_PROPER_SG] > 700 ||
                                   nx[EN_POS_NOUN_SG] > 600 || nx[EN_POS_NOUN_PL] > 600) &&
                                  !IN_TBL(w[i].s, w[i].n, tbl_adj_first) &&
                                  !is_clear_verb_later(w, emit, i + 1, nw);
                if (nx_obj || nx_prep_non_of) {
                    emit[i][EN_POS_VERB_BASE] += 1150;
                    emit[i][EN_POS_NOUN_SG] -= 450;
                    emit[i][EN_POS_ADJ] -= 450;
                } else if (nx_bare_np && !is_singular_s_ending(w[i].s, w[i].n) &&
                           !looks_plural_s(w[i].s, w[i].n)) {
                    emit[i][EN_POS_VERB_BASE] += 950;
                    emit[i][EN_POS_NOUN_SG] -= 350;
                }
            }
        }

        /* S5. Causative / perception bare infinitive ("Nora had the machine present her with..."). */
        if (IN_TBL(w[i].s, w[i].n, tbl_causative) && i + 2 < nw) {
            bool is_have_caus = key_is(w[i].s, w[i].n, "have") ||
                                key_is(w[i].s, w[i].n, "has") || key_is(w[i].s, w[i].n, "had");
            /* Do not mistake inverted perfect questions ("Have you read...?", "Has John read...?")
               for causatives. */
            bool inv_have_q = is_have_caus && is_clause_start(w, i) &&
                              (w[i].qmark != 0 || !key_is(w[i].s, w[i].n, "have") ||
                               emit[i + 1][EN_POS_PRON_SUBJ_PL] > 700);
            uint32_t lim = i + 5 < nw ? i + 5 : nw;

            for (uint32_t j = i + 2; !inv_have_q && j < lim; j++) {
                bool valid_head, valid_comp;
                if (w[j].pbreak != 0)
                    break;
                if (emit[j][EN_POS_PREP] > 700 || emit[j][EN_POS_CONJ_COORD] > 700)
                    break;
                if (!can_be_base_verb(emit[j]) || emit[j][EN_POS_DET] > 0 ||
                    emit[j][EN_POS_AUX_BE] > 0 || j + 1 >= nw || w[j + 1].pbreak != 0)
                    continue;
                /* Word j-1 must be an NP head (noun/proper/pronoun), never an adjective like "slight". */
                valid_head = emit[j - 1][EN_POS_DET] < 0 && emit[j - 1][EN_POS_PREP] < 0 &&
                             emit[j - 1][EN_POS_ADJ] < 700 &&
                             (emit[j - 1][EN_POS_NOUN_SG] > 500 || emit[j - 1][EN_POS_NOUN_PL] > 500 ||
                              emit[j - 1][EN_POS_PROPER_SG] > 500 || emit[j - 1][EN_POS_PRON_OBJ] > 700);
                /* For have/has/had, require direct object or particle after the bare infinitive
                   (never a locative PP like "has a slight bow in her hair"). */
                valid_comp = emit[j + 1][EN_POS_PRON_OBJ] > 700 || emit[j + 1][EN_POS_DET] > 700 ||
                             emit[j + 1][EN_POS_PART] > 750 ||
                             (!is_have_caus && emit[j + 1][EN_POS_PREP] > 700);
                if (valid_head && valid_comp) {
                    emit[j][EN_POS_VERB_BASE] += 1150;
                    emit[j][EN_POS_NOUN_SG] -= 500;
                    break;
                }
            }
        }

        /* Plural numeral / quantifier NP agreement ("Three brick houses burned", "Many city permits"). */
        if ((emit[i][EN_POS_NUM] > 700 || emit[i][EN_POS_QUANT_PL] > 700) &&
            !key_is(w[i].s, w[i].n, "one") && i + 2 < nw && w[i + 1].pbreak == 0 && w[i + 2].pbreak == 0 &&
            (emit[i + 1][EN_POS_ADJ] > 400 || emit[i + 1][EN_POS_NOUN_SG] > 600) &&
            emit[i + 2][EN_POS_NOUN_PL] > 500 && emit[i + 2][EN_POS_VERB_3SG] > 500) {
            emit[i + 2][EN_POS_NOUN_PL] += 700;
            emit[i + 2][EN_POS_VERB_3SG] -= 700;
        }
    }

    /* S6. Bare 2-word title/heading guard ("NixOS updates.", "Company records."). */
    if (nw == 2 && w[1].pbreak == 0 &&
        emit[0][EN_POS_PRON_SUBJ_SG] < 0 && emit[0][EN_POS_PRON_SUBJ_PL] < 0 &&
        emit[0][EN_POS_DET] < 0 && emit[0][EN_POS_AUX_DO] < 0 && emit[0][EN_POS_MODAL] < 0 &&
        emit[1][EN_POS_NOUN_PL] > 500 && emit[1][EN_POS_VERB_3SG] > 500 &&
        !IN_TBL(w[1].s, w[1].n, tbl_intrans_s)) {
        emit[1][EN_POS_NOUN_PL] += 420;
    }
}

/* ---- post-Viterbi coordination, narrative, and tense refinement ----------------------------- */

static bool has_past_time_cue(const en_pos_word *w, uint32_t nw)
{
    for (uint32_t i = 0; i < nw; i++) {
        if (IN_TBL(w[i].s, w[i].n, tbl_past_cues))
            return true;
        if (key_is(w[i].s, w[i].n, "last") && i + 1 < nw &&
            IN_TBL(w[i + 1].s, w[i + 1].n, tbl_time_units))
            return true;
    }
    return false;
}

static bool has_habitual_cue(const en_pos_word *w, uint32_t nw)
{
    for (uint32_t i = 0; i < nw; i++)
        if (IN_TBL(w[i].s, w[i].n, tbl_habitual))
            return true;
    return false;
}

static bool is_vp_complement(const en_pos_word *w, const uint8_t *tags, uint32_t j, uint32_t nw)
{
    if (j >= nw || w[j].pbreak != 0)
        return false;
    return tags[j] == EN_POS_DET || tags[j] == EN_POS_PRON_OBJ || tags[j] == EN_POS_PART ||
           tags[j] == EN_POS_ADV || tags[j] == EN_POS_TO ||
           (tags[j] == EN_POS_PREP && !key_is(w[j].s, w[j].n, "of"));
}

static void refine_window(const en_pos_word *w, uint32_t nw, int16_t emit[][EN_POS_N],
                          uint8_t *tags)
{
    /* R1. Coordination propagation ("will moderate and alternate", "must plan and delegate",
           "will moderate the moderate debate and alternate between alternate routes"). */
    for (uint32_t c = 1; c + 1 < nw; c++) {
        uint32_t t;
        uint8_t left_v = EN_POS_N;
        bool direct_v;

        if (tags[c] != EN_POS_CONJ_COORD)
            continue;
        t = c + 1;
        if (t + 1 < nw && w[t + 1].pbreak == 0 && tags[t] == EN_POS_ADV)
            t++;
        if (w[t].pbreak != 0 || !can_be_any_verb(emit[t]))
            continue;
        if (en_pos_is_main_verb(tags[t]))
            continue;
        if (tags[t] != EN_POS_NOUN_SG && tags[t] != EN_POS_ADJ && tags[t] != EN_POS_NOUN_PL)
            continue;

        direct_v = en_pos_is_main_verb(tags[c - 1]);
        if (direct_v) {
            left_v = tags[c - 1];
        } else {
            /* Scan back in clause for governing verb tag. */
            for (int32_t j = (int32_t)c - 1; j >= 0; j--) {
                if (tags[j] == EN_POS_VERB_BASE || tags[j] == EN_POS_VERB_3SG ||
                    tags[j] == EN_POS_VERB_PAST || tags[j] == EN_POS_VERB_PART) {
                    left_v = tags[j];
                    break;
                }
                if (w[j].pbreak != 0 && j < (int32_t)c)
                    break;
            }
        }
        if (left_v == EN_POS_N)
            continue;
        if (direct_v || is_vp_complement(w, tags, t + 1, nw)) {
            if (left_v == EN_POS_VERB_BASE && emit[t][EN_POS_VERB_BASE] > 0)
                tags[t] = EN_POS_VERB_BASE;
            else if (left_v == EN_POS_VERB_3SG && emit[t][EN_POS_VERB_3SG] > 0)
                tags[t] = EN_POS_VERB_3SG;
            else if (left_v == EN_POS_VERB_PAST && emit[t][EN_POS_VERB_PAST] > 0)
                tags[t] = EN_POS_VERB_PAST;
            else if (left_v == EN_POS_VERB_PART && emit[t][EN_POS_VERB_PART] > 0)
                tags[t] = EN_POS_VERB_PART;
        }
    }

    /* R2. Sequential narrative ", then <past-verb>" ("I read the tear..., then dove into..."). */
    for (uint32_t i = 1; i + 1 < nw; i++) {
        if (!key_is(w[i].s, w[i].n, "then"))
            continue;
        if (w[i].pbreak == 0 && tags[i - 1] != EN_POS_CONJ_COORD)
            continue;
        if (w[i + 1].pbreak != 0)
            continue;
        if (emit[i + 1][EN_POS_VERB_PAST] > 500 &&
            (is_vp_complement(w, tags, i + 2, nw) || i + 2 == nw || w[i + 2].pbreak != 0)) {
            tags[i + 1] = EN_POS_VERB_PAST;
        }
    }

    /* R3. Unattached declarative verb rescue (e.g. "The swimmer dove into the pool."). */
    {
        uint32_t pstart = 0;
        while (pstart < nw) {
            uint32_t pend = pstart + 1;
            bool has_finite = false;

            while (pend < nw && w[pend].pbreak == 0)
                pend++;
            for (uint32_t j = pstart; j < pend; j++)
                if (en_pos_is_main_verb(tags[j]) || tags[j] == EN_POS_AUX_BE ||
                    tags[j] == EN_POS_AUX_HAVE || tags[j] == EN_POS_AUX_DO ||
                    tags[j] == EN_POS_MODAL) {
                    has_finite = true;
                    break;
                }
            if (!has_finite) {
                for (uint32_t j = pstart + 1; j + 1 < pend; j++) {
                    if (!en_pos_is_noun(tags[j - 1]) && tags[j - 1] != EN_POS_PRON_SUBJ_SG &&
                        tags[j - 1] != EN_POS_PRON_SUBJ_PL)
                        continue;
                    if (key_is(w[j].s, w[j].n, "dove") &&
                        IN_TBL(w[j + 1].s, w[j + 1].n, tbl_dove_dir)) {
                        tags[j] = EN_POS_VERB_PAST;
                        break;
                    }
                    if (key_is(w[j].s, w[j].n, "wound") &&
                        (j < 2 || tags[j - 1] != EN_POS_DET) &&
                        is_vp_complement(w, tags, j + 1, pend)) {
                        tags[j] = EN_POS_VERB_PAST;
                        break;
                    }
                    if (tags[j] == EN_POS_NOUN_PL && emit[j][EN_POS_VERB_3SG] > 500 &&
                        (tags[j - 1] == EN_POS_NOUN_SG || tags[j - 1] == EN_POS_PROPER_SG) &&
                        is_vp_complement(w, tags, j + 1, pend)) {
                        tags[j] = EN_POS_VERB_3SG;
                        break;
                    }
                }
            }
            pstart = pend;
        }
    }

    /* R4. Past-tense discourse propagation for read/reread/misread. */
    {
        bool past_ctx = has_past_time_cue(w, nw);
        bool hab_ctx = has_habitual_cue(w, nw);

        if (!past_ctx) {
            for (uint32_t i = 0; i < nw; i++)
                if (tags[i] == EN_POS_VERB_PAST &&
                    !key_is(w[i].s, w[i].n, "read") && !key_is(w[i].s, w[i].n, "reread") &&
                    !key_is(w[i].s, w[i].n, "misread")) {
                    past_ctx = true;
                    break;
                }
        }
        if (past_ctx && !hab_ctx) {
            for (uint32_t i = 1; i < nw; i++) {
                if (tags[i] != EN_POS_VERB_BASE)
                    continue;
                if (!key_is(w[i].s, w[i].n, "read") && !key_is(w[i].s, w[i].n, "reread") &&
                    !key_is(w[i].s, w[i].n, "misread"))
                    continue;
                /* Do not override infinitive, modal, or do-support ("to read", "did not read"). */
                if (tags[i - 1] == EN_POS_TO || tags[i - 1] == EN_POS_MODAL ||
                    tags[i - 1] == EN_POS_AUX_DO)
                    continue;
                if (tags[i - 1] == EN_POS_NEG && i >= 2 &&
                    (tags[i - 2] == EN_POS_MODAL || tags[i - 2] == EN_POS_AUX_DO))
                    continue;
                if (tags[i - 1] == EN_POS_ADV && i >= 2 &&
                    (tags[i - 2] == EN_POS_MODAL || tags[i - 2] == EN_POS_AUX_DO ||
                     tags[i - 2] == EN_POS_TO))
                    continue;
                if (tags[i - 1] == EN_POS_PRON_SUBJ_PL || tags[i - 1] == EN_POS_NOUN_PL ||
                    tags[i - 1] == EN_POS_ADV || tags[i - 1] == EN_POS_CONJ_COORD)
                    tags[i] = EN_POS_VERB_PAST;
            }
        }
    }

    /* R5. Predicate-internal PP noun-compound guard: inside a PP after an earlier predicate
           or clause-initial ADJ ("Full of metal objects nearby", "He spoke of city permits
           locally"), PREP + NOUN_SG + X cannot make X a finite 3sg verb when X is NOUN_PL-eligible. */
    {
        uint32_t pstart = 0;
        while (pstart < nw) {
            uint32_t pend = pstart + 1;
            bool seen_pred = false;

            while (pend < nw && w[pend].pbreak == 0)
                pend++;
            for (uint32_t i = pstart; i < pend; i++) {
                if (tags[i] == EN_POS_VERB_3SG && emit[i][EN_POS_NOUN_PL] >= 500 &&
                    i >= pstart + 2 && tags[i - 2] == EN_POS_PREP &&
                    (tags[i - 1] == EN_POS_NOUN_SG || tags[i - 1] == EN_POS_ADJ) &&
                    (seen_pred || (i - 2 == pstart + 1 && tags[pstart] == EN_POS_ADJ))) {
                    tags[i] = EN_POS_NOUN_PL;
                    continue;
                }
                if (en_pos_is_main_verb(tags[i]) || tags[i] == EN_POS_AUX_BE ||
                    tags[i] == EN_POS_AUX_HAVE || tags[i] == EN_POS_AUX_DO ||
                    tags[i] == EN_POS_MODAL)
                    seen_pred = true;
            }
            pstart = pend;
        }
    }
}

/* ---- Viterbi decoder over one window (nw <= POS_WIN) ---------------------------------------- */

/* tag_window's lattice, on the scratch stack (base/scratch.h). */
struct tag_tmp {
    int16_t emit[POS_WIN][EN_POS_N];
    uint8_t back[POS_WIN][EN_POS_N];
    int32_t dp_prev[EN_POS_N];
    int32_t dp_curr[EN_POS_N];
};

static void tag_window_with(const clarus_langdata *d, const en_pos_word *w, uint32_t nw, uint8_t *tags,
                            struct tag_tmp *tmp)
{
    int16_t (*emit)[EN_POS_N] = tmp->emit;
    uint8_t (*back)[EN_POS_N] = tmp->back;
    int32_t *dp_prev = tmp->dp_prev;
    int32_t *dp_curr = tmp->dp_curr;
    int best_t = EN_POS_NOUN_SG;
    int32_t best_v = POS_NEG_INF * 1024;

    for (uint32_t i = 0; i < nw; i++)
        emit_token(d, &w[i], i, emit[i]);
    apply_structural_signals(w, nw, emit);

    for (int t = 0; t < EN_POS_N; t++) {
        dp_prev[t] = (int32_t)start_score(t) + (int32_t)emit[0][t];
        back[0][t] = 0;
    }

    for (uint32_t i = 1; i < nw; i++) {
        bool brk = w[i].pbreak != 0;

        for (int curr = 0; curr < EN_POS_N; curr++) {
            int32_t bval = POS_NEG_INF * 1024;
            uint8_t bprev = 0;

            for (int prev = 0; prev < EN_POS_N; prev++) {
                int32_t tr = brk ? ((int32_t)end_score(prev) + (int32_t)start_score(curr)) / 2
                                 : (int32_t)trans_score(prev, curr);
                int32_t sc = dp_prev[prev] + tr;

                if (sc > bval) {
                    bval = sc;
                    bprev = (uint8_t)prev;
                }
            }
            dp_curr[curr] = bval + (int32_t)emit[i][curr];
            back[i][curr] = bprev;
        }
        memcpy(dp_prev, dp_curr, sizeof tmp->dp_prev);
    }

    for (int t = 0; t < EN_POS_N; t++) {
        int32_t sc = dp_prev[t] + (int32_t)end_score(t);

        if (sc > best_v) {
            best_v = sc;
            best_t = t;
        }
    }

    tags[nw - 1] = (uint8_t)best_t;
    for (uint32_t i = nw - 1; i > 0; i--)
        tags[i - 1] = back[i][tags[i]];

    refine_window(w, nw, emit, tags);
}

/* Tags the window. Returns 0, or CLARUS_E_NOMEM when the scratch stack has no room for the
   lattice (the tags are then left as they were). */
static int tag_window(const clarus_langdata *d, const en_pos_word *w, uint32_t nw, uint8_t *tags)
{
    size_t mark;
    struct tag_tmp *t;

    if (nw == 0)
        return 0;
    mark = clarus_scratch_mark();
    t = CLARUS_SCRATCH_NEW(struct tag_tmp, 1);
    if (t != NULL)
        tag_window_with(d, w, nw, tags, t);
    clarus_scratch_release(mark);
    return t != NULL ? 0 : CLARUS_E_NOMEM;
}

/* ---- public API (pos.h) --------------------------------------------------------------------- */

int en_pos_tag_words(const clarus_langdata *d, const en_pos_word *words, uint32_t nw,
                     uint8_t *tags)
{
    uint32_t pos = 0;

    if (nw == 0)
        return 0;
    if (words == NULL || tags == NULL)
        return CLARUS_E_ARG;
    if (nw <= POS_WIN)
        return tag_window(d, words, nw, tags);
    while (pos < nw) {
        uint32_t len = nw - pos > POS_WIN ? POS_WIN : nw - pos;
        uint8_t wtags[POS_WIN];
        uint32_t keep_from = pos == 0 ? 0 : POS_OVERLAP / 2;

        int rc = tag_window(d, words + pos, len, wtags);

        if (rc != 0)
            return rc;
        for (uint32_t i = keep_from; i < len; i++)
            tags[pos + i] = wtags[i];
        if (pos + len >= nw)
            break;
        pos += POS_WIN - POS_OVERLAP;
    }
    return 0;
}

/* en_pos_tag_phrase's words and their keys, on the scratch stack (base/scratch.h). */
struct phrase_tmp {
    en_pos_word words[POS_WIN];
    uint8_t     keys[POS_WIN][POS_KEY_MAX];
};

static int tag_phrase_with(const clarus_front *fe, const clarus_stretch *u, uint32_t phrase_idx,
                           uint8_t *tags, uint32_t cap, struct phrase_tmp *t)
{
    const clarus_phrase *ph;
    en_pos_word *words = t->words;
    uint8_t (*keys)[POS_KEY_MAX] = t->keys;
    uint32_t w0, nw, done = 0;
    bool qmark = false;

    if (fe == NULL || u == NULL || tags == NULL || phrase_idx >= u->nphrase)
        return CLARUS_E_ARG;
    ph = &u->phrase[phrase_idx];
    w0 = ph->word0;
    nw = ph->nword;
    if (w0 + nw > u->nword)
        return CLARUS_E_ARG;
    if (nw > cap)
        nw = cap;
    if (nw == 0)
        return 0;
    if (strchr((const char *)u->word[w0 + nw - 1].after, '?') != NULL)
        qmark = true;

    while (done < nw) {
        uint32_t chunk = nw - done > POS_WIN ? POS_WIN : nw - done;
        uint8_t ctags[POS_WIN];

        for (uint32_t i = 0; i < chunk; i++) {
            const uint8_t *s = NULL;
            size_t n = 0, m = 0;
            bool wcap = false;
            uint32_t wi = w0 + done + i;

            if (clarus_front_word_text(fe, wi, &s, &n, &wcap) == 0 && s != NULL) {
                for (size_t k = 0; k < n && m < POS_KEY_MAX; k++) {
                    uint8_t c = s[k];
                    if (c >= 'A' && c <= 'Z') c = (uint8_t)(c - 'A' + 'a');
                    if ((c >= 'a' && c <= 'z') || c == '\'')
                        keys[i][m++] = c;
                }
            }
            words[i].s = keys[i];
            words[i].n = (uint32_t)m;
            words[i].cap = (uint8_t)(wcap ? 1 : 0);
            words[i].letter = (uint8_t)((u->word[wi].flags & CLARUS_W_LETTER) != 0);
            words[i].pbreak = 0;
            words[i].qmark = (uint8_t)(qmark ? 1 : 0);
        }
        int rc = tag_window(clarus_front_data(fe), words, chunk, ctags);

        if (rc != 0)
            return rc;
        memcpy(tags + done, ctags, chunk);
        done += chunk;
    }
    return 0;
}

int en_pos_tag_phrase(const clarus_front *fe, const clarus_stretch *u, uint32_t phrase_idx,
                      uint8_t *tags, uint32_t cap)
{
    size_t mark = clarus_scratch_mark();
    struct phrase_tmp *t = CLARUS_SCRATCH_NEW(struct phrase_tmp, 1);
    int rc = t != NULL ? tag_phrase_with(fe, u, phrase_idx, tags, cap, t) : CLARUS_E_NOMEM;

    clarus_scratch_release(mark);
    return rc;
}
