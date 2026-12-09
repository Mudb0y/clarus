/*
 * model/feat_list.h -- the feature lists themselves, one line a feature, as lists of macros.
 *
 * Included by model/feat_schema.c (which turns each into a table entry) and by model/feat.c
 * (which turns each into an enumerator, so that the extractor and the list cannot disagree about
 * where a feature stands). It includes nothing and depends on nothing, so that feat_schema.c
 * stays compilable for the host (the data compiler holds the lists of the build it belongs to).
 *
 * A list is written for two macros: C(id, "name", domain, tier) for a category and
 * I(id, "name", tier) for an integer. The domain is an CLARUS_FD_ suffix; the tier is model/feat.h's.
 * The order within a list is the position a model binds to by name, so new features can be
 * appended safely without breaking existing models. Names are stable: they appear in model files.
 *
 * Value derivation and horizon sentinel behaviour follow model/feat.h and model/feat.c.
 */
#ifndef CLARUS_FEAT_LIST_H
#define CLARUS_FEAT_LIST_H

/* The word's and the phrase's fields as the segment tool prints them (tier 3). `p` is the prefix
   of the set's enumerators. */
#define CLARUS_FL_WORD(C, I, p) \
    C(p##_W_TYPE,    "w_type",    CODE, 3) \
    C(p##_W_ACCENT,  "w_accent",  CODE, 3) \
    C(p##_W_STEP,    "w_step",    CODE, 3) \
    C(p##_W_EMPH,    "w_emph",    CODE, 3) \
    C(p##_W_BREAK,   "w_break",   CODE, 3) \
    C(p##_W_FIRST,   "w_first",   BOOL, 3) \
    C(p##_W_LAST,    "w_last",    BOOL, 3) \
    I(p##_W_NSYL,    "w_nsyl",          3) \
    I(p##_SYL_IN_W,  "syl_in_word",     3) \
    I(p##_SYL_FROM_END, "syl_from_end", 3) \
    C(p##_SYL_LAST,  "syl_last",  BOOL, 3) \
    I(p##_SYL_TO_END,"syl_to_end",      3) \
    I(p##_W_TO_END,  "w_to_end",        3) \
    C(p##_P_TYPE,    "p_type",    CODE, 3) \
    C(p##_P_NUCLEAR, "p_nuclear", CODE, 3) \
    C(p##_P_PHRASE,  "p_phrase",  CODE, 3) \
    C(p##_P_BOUNDARY,"p_boundary",CODE, 3) \
    C(p##_P_BREAK,   "p_break",   CODE, 3)

/* The nine working numbers of the voice in force (tier 3). */
#define CLARUS_FL_VOICE(C, I, p) \
    I(p##_V_GENDER, "v_gender", 3) I(p##_V_HEAD,  "v_head",  3) I(p##_V_PITCH,  "v_pitch",  3) \
    I(p##_V_RANGE,  "v_range",  3) I(p##_V_ROUGH, "v_rough", 3) I(p##_V_BREATH, "v_breath", 3) \
    I(p##_V_SPEED,  "v_speed",  3) I(p##_V_GAIN,  "v_gain",  3) I(p##_V_VOLUME, "v_volume", 3)

/* Stage C: one vector for each phone. */
#define CLARUS_FL_REALISE(C, I) \
    C(R_PH,         "ph",         PHONEME, 1) \
    C(R_PH_PREV,    "ph_prev",    PHONEME, 1) \
    C(R_PH_NEXT,    "ph_next",    PHONEME, 1) \
    C(R_CLS,        "cls",        CLASS,   1) \
    C(R_CLS_PREV,   "cls_prev",   CLASS,   1) \
    C(R_CLS_NEXT,   "cls_next",   CLASS,   1) \
    C(R_STRESS,     "stress",     STRESS,  1) \
    C(R_JU_BEFORE,  "ju_before",  JUNCTURE,1) \
    C(R_JU_AFTER,   "ju_after",   JUNCTURE,1) \
    C(R_PH_PREV2,   "ph_prev2",   PHONEME, 2) \
    C(R_PH_NEXT2,   "ph_next2",   PHONEME, 2) \
    C(R_PH_NEXT3,   "ph_next3",   PHONEME, 2) \
    C(R_PLACE,      "place",      PLACE,   2) \
    C(R_VOICED,     "voiced",     BOOL,    2) \
    C(R_POS_SYL,    "pos_syl",    POS,     2) \
    C(R_POS_WORD,   "pos_word",   POS,     2) \
    C(R_POS_PHRASE, "pos_phrase", POS,     2) \
    C(R_SAME_SYL_PREV,  "same_syl_prev",  BOOL, 2) \
    C(R_SAME_SYL_NEXT,  "same_syl_next",  BOOL, 2) \
    C(R_SAME_WORD_PREV, "same_word_prev", BOOL, 2) \
    C(R_SAME_WORD_NEXT, "same_word_next", BOOL, 2) \
    I(R_SYL_NPH,    "syl_nph",             2) \
    I(R_PH_IN_SYL,  "ph_in_syl",           2) \
    C(R_NUCLEUS,    "nucleus",    BOOL,    2) \
    C(R_STRESS_PREV,"stress_prev",STRESS,  2) \
    C(R_STRESS_NEXT,"stress_next",STRESS,  2) \
    CLARUS_FL_WORD(C, I, R)

/* The context of a segment that stages D and F share (tiers 1 to 3). */
#define CLARUS_FL_SEGCTX(C, I, p) \
    C(p##_SND,       "snd",       SOUND,   1) \
    C(p##_SND_PREV,  "snd_prev",  SOUND,   1) \
    C(p##_SND_NEXT,  "snd_next",  SOUND,   1) \
    C(p##_CLS,       "cls",       CLASS,   1) \
    C(p##_CLS_PREV,  "cls_prev",  CLASS,   1) \
    C(p##_CLS_NEXT,  "cls_next",  CLASS,   1) \
    C(p##_STRESS,    "stress",    STRESS,  1) \
    C(p##_OF,        "of",        PHONEME, 1) \
    C(p##_ONSET,     "onset",     ONSET,   1) \
    C(p##_JU_BEFORE, "ju_before", JUNCTURE,1) \
    C(p##_JU_AFTER,  "ju_after",  JUNCTURE,1) \
    C(p##_SND_PREV2, "snd_prev2", SOUND,   2) \
    C(p##_SND_NEXT2, "snd_next2", SOUND,   2) \
    C(p##_SND_NEXT3, "snd_next3", SOUND,   2) \
    C(p##_PLACE,     "place",     PLACE,   2) \
    C(p##_VOICED,    "voiced",    BOOL,    2) \
    C(p##_POS_SYL,   "pos_syl",   POS,     2) \
    C(p##_POS_WORD,  "pos_word",  POS,     2) \
    C(p##_POS_PHRASE,"pos_phrase",POS,     2) \
    C(p##_SAME_SYL_PREV,  "same_syl_prev",  BOOL, 2) \
    C(p##_SAME_SYL_NEXT,  "same_syl_next",  BOOL, 2) \
    C(p##_SAME_WORD_PREV, "same_word_prev", BOOL, 2) \
    C(p##_SAME_WORD_NEXT, "same_word_next", BOOL, 2) \
    I(p##_SYL_NSEG,  "syl_nseg",           2) \
    I(p##_SEG_IN_SYL,"seg_in_syl",         2) \
    C(p##_NUCLEUS,   "nucleus",   BOOL,    2) \
    C(p##_PAUSE,     "pause",     BOOL,    2) \
    C(p##_CLOSING,   "closing",   BOOL,    2) \
    CLARUS_FL_WORD(C, I, p) \
    C(p##_CARRY,     "carry",     CARRY,   3) \
    C(p##_PAUSE_AFTER,"pause_after",PAUSE, 3) \
    I(p##_PAUSE_MS,  "pause_ms",           3) \
    CLARUS_FL_VOICE(C, I, p)

/* Stage F and transition timing: per segment. Includes adjacent syllable stress, active voice
   configuration (formant count, 8 kHz rate flag, voice class), and settled timing pieces
   (placing `interior` before `lead` and `dur` so short-interior ties resolve to it). */
#define CLARUS_FL_LOCAL(C, I) \
    CLARUS_FL_SEGCTX(C, I, L) \
    C(L_STRESS_PREV,  "stress_prev",  STRESS, 2) \
    C(L_STRESS_NEXT,  "stress_next",  STRESS, 2) \
    C(L_ONSET_NEXT,   "onset_next",   ONSET,  2) \
    C(L_SAME_SYL_NEXT2,  "same_syl_next2",  BOOL, 2) \
    C(L_SAME_WORD_NEXT2, "same_word_next2", BOOL, 2) \
    C(L_CLOSING_NEXT, "closing_next", BOOL,   2) \
    I(L_V_NF,         "v_nf",                 3) \
    C(L_V_RATE8K,     "v_rate8k",     BOOL,   3) \
    I(L_V_CLASS,      "v_class",              3) \
    I(L_INTERIOR,  "interior",  4) \
    I(L_LEAD,      "lead",      4) \
    I(L_FOLD,      "fold",      4) \
    I(L_DUR,       "dur",       4) \
    I(L_TAIL,      "tail",      4) \
    I(L_PREV_DUR,  "prev_dur",  4) \
    I(L_NEXT_LEAD, "next_lead", 4) \
    I(L_NEXT_DUR,  "next_dur",  4)

/* Stage D: per segment, the pieces of the sound's own span. Includes stress of +-1 and +-2
   syllables (used by nucleus totals) and settled upstream piece durations (tier 4). */
#define CLARUS_FL_DUR(C, I) \
    CLARUS_FL_SEGCTX(C, I, D) \
    C(D_W_ACCENT_PREV, "w_accent_prev", CODE, 3) \
    C(D_STRESS_PREV,   "stress_prev",   STRESS, 2) \
    C(D_STRESS_NEXT,   "stress_next",   STRESS, 2) \
    C(D_STRESS_PREV2,  "stress_prev2",  STRESS, 2) \
    C(D_STRESS_NEXT2,  "stress_next2",  STRESS, 2) \
    I(D_LEAD,      "lead",      4) \
    I(D_FOLD,      "fold",      4) \
    I(D_PREV_LEAD, "prev_lead", 4) \
    I(D_PREV_DUR,  "prev_dur",  4) \
    I(D_NEXT_LEAD, "next_lead", 4) \
    I(D_NEXT_DUR,  "next_dur",  4) \
    I(D_SYL_PRE,   "syl_pre_dur",  4) \
    I(D_SYL_POST,  "syl_post_dur", 4) \
    I(D_TONE,      "tone",         1) \
    I(D_TONE_PREV, "tone_prev",    2) \
    I(D_TONE_NEXT, "tone_next",    2)

/* Stage D: per pause segment. */
#define CLARUS_FL_PAUSE(C, I) \
    C(Q_KIND,      "kind",      PAUSE,   1) \
    C(Q_IN_PHRASE, "in_phrase", BOOL,    1) \
    C(Q_PREV_SND,  "prev_snd",  SOUND,   1) \
    C(Q_PREV_CLS,  "prev_cls",  CLASS,   1) \
    C(Q_NEXT_SND,  "next_snd",  SOUND,   1) \
    I(Q_MARK,      "mark",               1) \
    I(Q_MARK_LEN,  "mark_len",           1) \
    C(Q_FOLLOWS_PAUSE, "follows_pause", BOOL, 2) \
    C(Q_PRECEDES_PAUSE,"precedes_pause",BOOL, 2) \
    I(Q_RUN_INDEX, "run_index",          2) \
    C(Q_CLOSING,   "closing",   BOOL,    2) \
    C(Q_AT_START,  "at_start",  BOOL,    2) \
    C(Q_PREV_STRESS,"prev_stress",STRESS,2) \
    I(Q_MARK2,     "mark2",              2) \
    I(Q_MS_IN,     "ms_in",              3) \
    C(Q_P_TYPE,    "p_type",    CODE,    3) \
    C(Q_P_NUCLEAR, "p_nuclear", CODE,    3) \
    C(Q_P_PHRASE,  "p_phrase",  CODE,    3) \
    C(Q_P_BOUNDARY,"p_boundary",CODE,    3) \
    C(Q_P_BREAK,   "p_break",   CODE,    3) \
    I(Q_P_NWORD,   "p_nword",            3) \
    I(Q_P_NSYL,    "p_nsyl",             3) \
    I(Q_P_INDEX,   "p_index",            3) \
    C(Q_P_LAST,    "p_last",    BOOL,    3) \
    C(Q_W_ACCENT,  "w_accent",  CODE,    3) \
    C(Q_CARRY,     "carry",     CARRY,   3) \
    CLARUS_FL_VOICE(C, I, Q) \
    I(Q_LEAD,      "lead",               4) \
    I(Q_PREV_DUR,  "prev_dur",           4)

/* Stage E: per syllable. Tier 4 holds stage state and settled syllable pieces. The five features
   after `nseg` describe neighbouring sounds around the nucleus; the four after `accent_next` track
   distance to the next accent/stress; `acc1`..`acc3` expose raw next-syllable accents for models
   with custom accent thresholds; `syl_to_accent`/`acc_to_come` use the language's
   `CLARUS_CODE_ACCENT_MIN` threshold (needed for phrase-level height planning such as in Spanish).
   `h_next`, `law_kind`, and `item_count` hold per-item state updated during stage E generation
   (remaining "not yet" until assigned). `w_class` (CLARUS_WC_*: 1 closed-class, 2 other, 3 verb)
   defaults to 2 when left unset by text analysis or traced inputs. */

#define CLARUS_FL_PITCH(C, I) \
    C(Y_STRESS,    "stress",    STRESS,  1) \
    C(Y_NUC_SND,   "nuc_snd",   SOUND,   1) \
    C(Y_NUC_CLS,   "nuc_cls",   CLASS,   1) \
    I(Y_TONE,      "tone",               1) \
    C(Y_POS_WORD,  "pos_word",  POS,     2) \
    C(Y_STRESS_PREV,"stress_prev",STRESS,2) \
    C(Y_STRESS_NEXT,"stress_next",STRESS,2) \
    I(Y_NSEG,      "nseg",               2) \
    C(Y_ONSET_CLS, "onset_cls", CLASS,   2) \
    I(Y_ONSET_N,   "onset_n",            2) \
    C(Y_PREV_CLS,  "prev_cls",  CLASS,   2) \
    C(Y_CODA_CLS,  "coda_cls",  CLASS,   2) \
    C(Y_NEXT_CLS,  "next_cls",  CLASS,   2) \
    CLARUS_FL_WORD(C, I, Y) \
    C(Y_W_ACCENT2, "w_accent2", CODE,    3) \
    C(Y_ACCENT_PREV,"accent_prev",CODE,  3) \
    C(Y_ACCENT_NEXT,"accent_next",CODE,  3) \
    C(Y_ACC_SYL1,  "acc_syl1",  CODE,    3) \
    C(Y_ACC_SYL2,  "acc_syl2",  CODE,    3) \
    C(Y_ACC_SYL3,  "acc_syl3",  CODE,    3) \
    I(Y_SYL_TO_STRESS,"syl_to_stress",   3) \
    I(Y_SYL_TO_ACCENT,"syl_to_accent",   3) \
    I(Y_ACC_TO_COME,"acc_to_come",       3) \
    I(Y_SYL_IN_P,  "syl_in_phrase",      3) \
    I(Y_W_IN_P,    "w_in_phrase",        3) \
    I(Y_P_NSYL,    "p_nsyl",             3) \
    I(Y_P_NWORD,   "p_nword",            3) \
    I(Y_P_INDEX,   "p_index",            3) \
    C(Y_P_LAST,    "p_last",    BOOL,    3) \
    C(Y_PAUSE_AFTER,"pause_after",PAUSE, 3) \
    I(Y_PAUSE_MS,  "pause_ms",           3) \
    CLARUS_FL_VOICE(C, I, Y) \
    I(Y_SYL_DUR,   "syl_dur",            4) \
    I(Y_NUC_DUR,   "nuc_dur",            4) \
    I(Y_PRE_DUR,   "pre_dur",            4) \
    I(Y_LAST_DT,   "last_dt",            4) \
    I(Y_LAST_V,    "last_v",             4) \
    I(Y_LAST_CLASS,"last_class",         4) \
    I(Y_ACCENTS,   "accents_so_far",     4) \
    I(Y_LAST_H,    "last_h",             4) \
    I(Y_LAST_HIGH, "last_high",          4) \
    I(Y_H_NEXT,    "h_next",             4) \
    I(Y_LAW_KIND,  "law_kind",           4) \
    I(Y_ITEM_COUNT,"item_count",         4) \
    C(Y_SAME_PHRASE,"same_phrase",BOOL,  4) \
    I(Y_W_CLASS,   "w_class",            3) \
    I(Y_TONE_PREV, "tone_prev",          2) \
    I(Y_TONE_NEXT, "tone_next",          2)

#endif /* CLARUS_FEAT_LIST_H */
