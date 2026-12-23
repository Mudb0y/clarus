/* English word groups compiled from lang/en/data/cues.rules. */
#ifndef CLARUS_EN_CUES_H
#define CLARUS_EN_CUES_H

#include "text/cues.h"

/* Compound splitting */
extern const uint8_t en_cue_roots3[];

/* Syllable spelling, titles and sentence accents */
extern const uint8_t en_cue_onsets[];
extern const uint8_t en_cue_name_onsets[];
extern const uint8_t en_cue_codas[];
extern const uint8_t en_cue_non_name_next[];
extern const uint8_t en_cue_accent_plural_nouns[];
extern const uint8_t en_cue_accent_singular_s[];
extern const uint8_t en_cue_accent_singular_endings[];
extern const uint8_t en_cue_accent_plural_quantifiers[];
extern const uint8_t en_cue_accent_past_verbs[];
extern const uint8_t en_cue_accent_singular_quantifiers[];
extern const uint8_t en_cue_accent_non_nouns[];
extern const uint8_t en_cue_accent_report_modifiers[];
extern const uint8_t en_cue_after_letter_a[];
extern const uint8_t en_cue_unsplit_ward[];

/* Number reading */
extern const uint8_t en_cue_roman_structure[];
extern const uint8_t en_cue_roman_title[];

/* Part of speech */
extern const uint8_t en_cue_indef_sg[];
extern const uint8_t en_cue_num_pl[];
extern const uint8_t en_cue_ordinal[];
extern const uint8_t en_cue_quant_pl[];
extern const uint8_t en_cue_deg_adv[];
extern const uint8_t en_cue_adv_common[];
extern const uint8_t en_cue_ly_non_adv[];
extern const uint8_t en_cue_ly_adj[];
extern const uint8_t en_cue_irreg_pl[];
extern const uint8_t en_cue_sg_s_word[];
extern const uint8_t en_cue_irreg_past[];
extern const uint8_t en_cue_irreg_part[];
extern const uint8_t en_cue_invar_verb[];
extern const uint8_t en_cue_adj_common[];
extern const uint8_t en_cue_adj_heteronym[];
extern const uint8_t en_cue_adj_first[];
extern const uint8_t en_cue_ed_always_adj[];
extern const uint8_t en_cue_ed_alternating[];
extern const uint8_t en_cue_copula[];
extern const uint8_t en_cue_causative[];
extern const uint8_t en_cue_ing_noun[];
extern const uint8_t en_cue_not_ing[];
extern const uint8_t en_cue_not_ed[];
extern const uint8_t en_cue_past_cues[];
extern const uint8_t en_cue_time_units[];
extern const uint8_t en_cue_habitual[];
extern const uint8_t en_cue_dove_dir[];
extern const uint8_t en_cue_intrans_s[];
extern const uint8_t en_cue_adj_suf_noun[];
extern const uint8_t en_cue_be_nt[];
extern const uint8_t en_cue_have_nt[];
extern const uint8_t en_cue_do_nt[];
extern const uint8_t en_cue_s_pron[];
extern const uint8_t en_cue_noun_ok[];

/* Pronunciation and nearby words */
extern const uint8_t en_cue_stress_shift_words[];
extern const uint8_t en_cue_adj_shift_words[];
extern const uint8_t en_cue_ate_words[];
extern const uint8_t en_cue_ed_adj_words[];
extern const uint8_t en_cue_voice_shift_words[];
extern const uint8_t en_cue_bass_fish[];
extern const uint8_t en_cue_bass_music[];
extern const uint8_t en_cue_lead_role[];
extern const uint8_t en_cue_lead_metal[];
extern const uint8_t en_cue_bow_ribbon_music[];
extern const uint8_t en_cue_bow_nautical[];
extern const uint8_t en_cue_bow_gesture_adj[];
extern const uint8_t en_cue_bow_gesture_verb[];
extern const uint8_t en_cue_tear_rip[];
extern const uint8_t en_cue_tear_eye[];
extern const uint8_t en_cue_row_bad[];
extern const uint8_t en_cue_row_verbs[];
extern const uint8_t en_cue_row_line_prev[];
extern const uint8_t en_cue_sewer_tailor[];
extern const uint8_t en_cue_sewer_drain[];
extern const uint8_t en_cue_axes_math[];
extern const uint8_t en_cue_primer_book[];
extern const uint8_t en_cue_drawer_artist[];
extern const uint8_t en_cue_number_numb[];
extern const uint8_t en_cue_pasty_pie[];
extern const uint8_t en_cue_putting_golf[];
extern const uint8_t en_cue_resign_again[];
extern const uint8_t en_cue_slough_marsh[];
extern const uint8_t en_cue_agape_love[];
extern const uint8_t en_cue_gallant_court[];
extern const uint8_t en_cue_bowed_o[];
extern const uint8_t en_cue_min_nums[];
extern const uint8_t en_cue_min_nouns[];

#endif
