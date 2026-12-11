/*
 * eci/eci_int.h -- the ECI layer's own declarations. Private to src/eci.
 *
 * An instance comprises two objects (docs/DESIGN.md). The ECI record declared here manages
 * thread-safety, parameter/voice getters, synthesis modes, and callbacks on the caller side.
 * The synchronous core engine (engine/engine.h) lives exclusively on the instance worker thread.
 *
 * FIELD OWNERSHIP:
 *
 *   caller-owned      written only inside published calls guarded by `in_call` (concurrent
 *                     calls fail immediately). Fields read by getters are also guarded by
 *                     `get_lock` so getters never block or fail.
 *   shared            input/ready queues and shared flags, protected by `q_lock`.
 *   worker-owned      the core engine and active message buffer.
 *
 * No mutex is ever held across a callback or across an engine call.
 *
 * Layer 8.
 */
#ifndef ECI_INT_H
#define ECI_INT_H

#include <stdatomic.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "eci.h"

#include "base/arena.h"
#include "base/base.h"
#include "base/thread.h"
#include "engine/engine.h"
#include "lang/lang.h"
#include "lang/langdata.h"
#include "text/dict.h"
#include "utt/ctl.h"

enum {
    ECI_PARAMS     = 36,    /* parameter numbers 0..35                                             */
    ECI_VOICES     = 17,    /* voice numbers 0..16                                                 */
    ECI_NAME_MAX   = 30,    /* bytes of a voice name, without its terminator                       */
    ECI_FILTER_IDS = 20,    /* registration numbers 0..19                                          */
    ECI_READY_CAP  = 4,     /* messages the worker may run ahead of delivery                       */
    ECI_REOFFER_MS = 30     /* retry delay when callback returns eciDataNotProcessed               */
};

/* ---- languages --------------------------------------------------------------------------------- */

/* Loaded language pack metadata (facts and presets must both be present to instantiate). */
typedef struct eci_langinfo {
    const clarus_lang *lang;
    clarus_langdata    d;          /* d.inv.facts and d.presets are never NULL in a filled record */
} eci_langinfo;

/* Fills *out for the language `word` names (its code-set byte is ignored). 0; CLARUS_E_ARG if the
   build has no such language; CLARUS_E_NOSYS or CLARUS_E_DATA if its pack cannot be read or lacks the
   facts or the presets. */
int  eci_lang_info(uint32_t word, eci_langinfo *out);

/* True if an instance may switch to `word` (including valid code-set byte when allow_code_set
   is true; plain dialect IDs only when false, as in eciNewEx and default parameters). */
bool eci_lang_usable(uint32_t word, bool allow_code_set);
int eci_usable_languages(uint32_t *out, int cap);

/* True if the language `word` is of the later lineage (CLARUS_LF_LATER_LINEAGE): it is sent only
   what the caller changes (text/annot.h clarus_annot_resend). */
bool eci_lang_later(uint32_t word);

/* The position of a language in the build's list, or -1. */
int  eci_lang_index(uint32_t word);

/* ---- settings as they travel to the engine ----------------------------------------------------- */

/* Everything the engine is told ahead of a piece of input, as one row of numbers. The order is
   the order in which a row is sent. */
enum {
    ECI_S_RATE = 0, ECI_S_WIDEBAND, ECI_S_PRESET,
    ECI_S_GENDER, ECI_S_HEAD, ECI_S_PITCH, ECI_S_FLUCT, ECI_S_ROUGH, ECI_S_BREATH, ECI_S_SPEED,
    ECI_S_VOLUME,
    ECI_S_TEXT_MODE, ECI_S_NUMBER_MODE, ECI_S_ABBREV, ECI_S_PHRASE_PRED, ECI_S_BUILTIN,
    ECI_S_PAUSE_MODE, ECI_S_WANT_PHON, ECI_S_ROMANISER, ECI_S_CLARITY,
    ECI_S_N
};
#define ECI_S_VOICE0 ECI_S_GENDER   /* the eight voice numbers are ECI_S_VOICE0 + k */

/* Snapshot of settings captured at the moment each input item is added (in both modes). */
typedef struct eci_snap {
    uint32_t language;          /* language word, code-set byte included                           */
    int32_t  v[ECI_S_N];        /* engine units                                                    */
    uint8_t  annot;             /* parameter 1 at that moment                                      */
    uint8_t  real;              /* parameter 8 at that moment                                      */
    uint8_t  force;             /* a "send everything again" event stood before this input         */
} eci_snap;

/* What the engine was last told. A field whose bit in `known` is clear has not been told at all
   and is sent whatever its value. */
typedef struct eci_sent {
    uint32_t language;
    uint32_t known;
    int32_t  v[ECI_S_N];
} eci_sent;


/* ---- queues ------------------------------------------------------------------------------------- */

/* One element of the queue synthesis mode 1 builds on the caller's side. */
typedef struct eci_elem {
    struct eci_elem *next;
    eci_snap snap;
    bool     is_mark;
    int32_t  index;
    unsigned flags;             /* CLARUS_TX_* for the text */
    size_t   n;
    uint8_t  text[];
} eci_elem;

typedef enum eci_cmd_kind {
    ECI_CMD_CTL = 0,            /* clarus_engine_put_ctl                                              */
    ECI_CMD_TEXT,               /* clarus_engine_put_text                                             */
    ECI_CMD_COMMIT,             /* clarus_engine_commit                                               */
    ECI_CMD_DICT,               /* clarus_engine_set_dict                                             */
    ECI_CMD_RENEW,              /* clarus_engine_renew; the caller waits for it                       */
    ECI_CMD_BEGIN               /* clarus_engine_begin(CLARUS_OUT_PHONEMES): what follows is reported    */
} eci_cmd_kind;

/* One thing for the worker to do. */
typedef struct eci_cmd {
    struct eci_cmd *next;
    eci_cmd_kind kind;
    uint32_t     gen;           /* the generation it was queued in; a stop begins another          */
    int32_t      cap;           /* samples a waveform message may carry; 0: nowhere to send any    */
    int32_t      room;          /* bytes a phoneme message may carry (a phoneme commit)            */
    clarus_ctl      ctl;           /* ECI_CMD_CTL; its payload is data[0..n)                          */
    unsigned     flags;         /* ECI_CMD_TEXT: CLARUS_TX_*                                          */
    uint32_t     language;      /* ECI_CMD_DICT, ECI_CMD_RENEW                                     */
    clarus_dictset *set;           /* ECI_CMD_DICT: a reference of the command's own, or NULL         */
    struct eci_msg *done;       /* ECI_CMD_COMMIT: the message that ends it, made with the command
                                   so that the end of an utterance can always be reported          */
    size_t       n;
    uint8_t      data[];
} eci_cmd;

#define ECI_MSG_DONE (-1)       /* the end of one commit; never shown to the callback */

/* One message for the callback: the published kind, and what it carries. */
typedef struct eci_msg {
    struct eci_msg *next;       /* the free list                                                   */
    int      kind;              /* eciWaveformBuffer .. eciAudioIndexReply, or ECI_MSG_DONE        */
    int32_t  value;             /* eciIndexReply                                                   */
    size_t   n;                 /* samples (waveform) or bytes                                     */
    size_t   cap;               /* bytes allocated at data                                         */
    uint8_t *data;
} eci_msg;

/* ---- dictionaries and filters -------------------------------------------------------------------- */

/* What an ECIDictHand points at. The set itself is text/dict.h's and is shared with the engine. */
typedef struct eci_dict {
    struct eci_dict *next;
    clarus_dictset *set;
    uint32_t     language;      /* the set's permanent language ID                                 */
    unsigned     volumes;       /* bit v: the language has volume v                                */
    uint32_t     cursor[CLARUS_DICT_VOLUMES];      /* one walk position a volume                      */
} eci_dict;

/* What an ECIFilterHand points at. */
typedef struct eci_filter {
    int     id;
    bool    active;
    clarus_buf out;                /* the last document read through this handle                      */
} eci_filter;

typedef struct eci_reg {
    bool        registered;
    bool        autoload;
    eci_filter *filter;         /* the handle made from this registration, or NULL                 */
} eci_reg;

/* ---- the instance --------------------------------------------------------------------------------- */

typedef struct eci_voice {
    int32_t eng[8];             /* engine units                                                    */
    int32_t real[8];            /* the same in real-world units; kept verbatim when caller set
                                   with eciRealWorldUnits enabled                                 */
    char    name[ECI_NAME_MAX + 1];
} eci_voice;

typedef struct eci_inst {
    atomic_flag  in_call;

    /* ---- the caller's: what the getters answer from (assigned under get_lock) ---- */
    clarus_mutex    get_lock;
    int32_t      param[ECI_PARAMS];     /* as the caller sees them (3 inverted, 5 as it was set)   */
    eci_voice    voice[ECI_VOICES];     /* 1..8 are not kept: they are the language's presets      */
    eci_langinfo cur;                   /* the language parameter 9 names                          */
    int32_t      last_index;

    /* ---- the caller's: the rest ---- */
    int32_t      phrase_pred;           /* parameter 11 as this instance has it                    */
    int32_t      preset;                /* parameter 17: the preset voice 0 was last copied from   */
    ECICallback  cb;
    void        *cb_data;
    short       *out;                   /* the caller's sample buffer; NULL: nowhere               */
    int32_t      out_cap;
    uint8_t     *phon;                  /* the caller's phoneme buffer, during eciGeneratePhonemes */
    int32_t      phon_room;
    bool         paused;
    bool         uncommitted;           /* mode-0 input, or settings alone, sent and not committed */
    int32_t      outstanding;           /* commits whose end has not been taken off the ready queue */
    eci_sent     sent;
    bool         resend;                /* send everything again with the next input               */
    eci_elem    *q1_head, *q1_tail;     /* the mode-1 queue                                        */
    eci_msg     *cur_msg;               /* taken off the ready queue and not yet answered with 1   */
    bool         offered;               /* ... and already shown to the callback once              */
    int64_t      not_before;            /* ... and not to be shown again before this               */
    void        *low;                   /* this instance's slot below 4 GiB, once it needed one    */
    bool         low_refused;
    eci_dict    *dicts;                 /* every set made on this instance                         */
    eci_dict   **in_force;              /* by position in the build's list of languages            */
    clarus_buf      dict_key, dict_tr;     /* what the dictionary calls last handed back              */
    eci_reg      reg[ECI_FILTER_IDS];
    bool         worker_started;

    /* ---- shared with the worker, under q_lock ---- */
    clarus_mutex    q_lock;
    clarus_cond     cv_work;               /* the worker waits here: input, a stop, room for a message */
    clarus_cond     cv_caller;             /* the caller waits here: a message, the worker's answers   */
    eci_cmd     *in_head, *in_tail;
    uint32_t     pending;               /* commands queued or being carried out                    */
    eci_msg     *ring[ECI_READY_CAP];   /* the ready queue                                         */
    unsigned     ring_head, ring_count;
    eci_msg     *free_msgs;
    uint32_t     gen;
    bool         stop_req;              /* a stop waits for the worker to forget                   */
    bool         quit;
    int          renew_result;
    int32_t      status;                /* ECI_SYNTHESIZINGERROR once a text came to nothing for want
                                           of a unit that could be spoken; reported only when
                                           CLARUS_ECI_STATUS is set, cleared by eciClearErrors          */

    /* ---- the worker's ---- */
    clarus_engine  *engine;
    clarus_thread   worker;
    eci_msg     *acc;                   /* the message being filled                                */
    uint32_t     wgen;                  /* the generation of the command in hand (under q_lock)    */
    int32_t      wcap, wroom;           /* what a waveform and a phoneme message may carry         */
} eci_inst;

/* ---- instance.c: making, ending, the worker, stopping --------------------------------------------- */

eci_inst *eci_inst_new(uint32_t language);
void      eci_inst_delete(eci_inst *in);
int       eci_do_reset(eci_inst *in);
void      eci_do_stop(eci_inst *in);

/* Queues a command for the worker, starting the worker if this is its first. Takes ownership of
   `c` (and of the set it refers to) whatever happens. 0, or CLARUS_E_NOMEM if no thread could be
   made. */
int       eci_enqueue(eci_inst *in, eci_cmd *c);
eci_cmd  *eci_cmd_new(eci_inst *in, eci_cmd_kind kind, const void *bytes, size_t n);
void      eci_msg_free(eci_msg *m);

/* ---- deliver.c: the callback protocol --------------------------------------------------------------- */

bool eci_is_speaking(eci_inst *in);
int  eci_do_speaking(eci_inst *in);
int  eci_do_synchronize(eci_inst *in);
int  eci_do_stop_call(eci_inst *in);
int  eci_do_pause(eci_inst *in, int pause);
/* Delivers until nothing more can come without further input. */
void eci_drain(eci_inst *in);

/* ---- input.c: text, marks, modes, phonemes ----------------------------------------------------------- */

int  eci_do_add_text(eci_inst *in, const void *text);
int  eci_do_insert_index(eci_inst *in, int index);
int  eci_do_synthesize(eci_inst *in);
int  eci_do_clear_input(eci_inst *in);
int  eci_do_generate_phonemes(eci_inst *in, int room, void *buffer);
int  eci_do_test_phrase(eci_inst *in);
void eci_queue1_clear(eci_inst *in);
void eci_snapshot(const eci_inst *in, eci_snap *s);
/* The engine is in `language` and has been told nothing else: a new instance, a reset, a change
   of language. */
void eci_sent_begin(eci_inst *in, uint32_t language);

/* ---- param.c: engine parameters and the default table --------------------------------------------------- */

int  eci_do_get_param(eci_inst *in, int parameter);
int  eci_do_set_param(eci_inst *in, int parameter, int value);
int  eci_default_get(int parameter);
int  eci_default_set(int parameter, int value);
uint32_t eci_default_language(void);
/* Gives an instance the parameters a new one starts with (`reset` false) or a reset one returns
   to (true: 4 and 6 are kept). The language is not touched. */
void eci_params_init(eci_inst *in, bool reset);
int  eci_set_language(eci_inst *in, uint32_t word);

/* ---- voice.c: the seventeen voices ------------------------------------------------------------------------ */

void eci_voices_init(eci_inst *in);
int  eci_do_copy_voice(eci_inst *in, int from, int to);
int  eci_do_get_voice_param(eci_inst *in, int voice, int parameter);
int  eci_do_set_voice_param(eci_inst *in, int voice, int parameter, int value);
int  eci_do_get_voice_name(eci_inst *in, int voice, void *name);
int  eci_do_set_voice_name(eci_inst *in, int voice, const void *name);
/* Mirror inline annotation changes to voice 0 (`value` in real units if `real`). Returns the
   resulting engine value or -1 if ignored. Updates both eng[] and real[] when `records` is set. */
int32_t eci_voice_mirror(eci_inst *in, int k, int32_t value, bool real, bool records);

/* ---- dicts.c: dictionary handles --------------------------------------------------------------------------- */

ECIDictHand eci_do_new_dict(eci_inst *in);
ECIDictHand eci_do_get_dict(eci_inst *in);
int         eci_do_set_dict(eci_inst *in, ECIDictHand dict);
ECIDictHand eci_do_delete_dict(eci_inst *in, ECIDictHand dict);
int         eci_do_load_dict(eci_inst *in, ECIDictHand dict, int volume, const void *filename);
int         eci_do_save_dict(eci_inst *in, ECIDictHand dict, int volume, const void *filename);
const char *eci_do_dict_lookup(eci_inst *in, ECIDictHand dict, int volume, const void *key);
int         eci_do_dict_lookup_a(eci_inst *in, ECIDictHand dict, int volume, const void *key,
                                 ECIInputText *translation, ECIPartOfSpeech *part);
int         eci_do_dict_find(eci_inst *in, ECIDictHand dict, int volume, ECIInputText *key,
                             ECIInputText *translation, bool first);
int         eci_do_update_dict(eci_inst *in, ECIDictHand dict, int volume, const void *key,
                               const void *translation);
void        eci_dicts_free(eci_inst *in);

/* ---- filters.c: the SSML reader's call protocol -------------------------------------------------------------- */

int           eci_do_register_filter(eci_inst *in, unsigned int id, void *entry, void *attribute,
                                     int autoload);
int           eci_do_unregister_filter(eci_inst *in, unsigned int id, void *attribute);
ECIFilterHand eci_do_new_filter(eci_inst *in, int id, int scope);
int           eci_do_delete_filter(eci_inst *in, ECIFilterHand filter);
int           eci_do_activate_filter(eci_inst *in, ECIFilterHand filter, bool on);
int           eci_do_set_filter(eci_inst *in, ECIFilterHand filter);
int           eci_do_update_filter(eci_inst *in, ECIFilterHand filter);
int           eci_do_get_filtered_text(eci_inst *in, ECIFilterHand filter, const void *text,
                                       char **out);
void          eci_filters_free(eci_inst *in);
/*
 * Filter a text buffer before passing it to the engine: if an SSML filter is active, or an
 * auto-loading filter claims the input as an SSML document, parses it into `*res` and returns 1
 * (setting `*claimed` when auto-loaded so caller sets eciInputType = 1). Returns 0 unchanged
 * otherwise, or a negative error.
 */
int           eci_filter_text(eci_inst *in, const uint8_t *s, size_t n, clarus_buf *res, bool *claimed);

#endif /* ECI_INT_H */
