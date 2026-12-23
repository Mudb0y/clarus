/*
 * tools/datac/kind_model.c -- kind `model`: a fitted model in its text form (*.clm), compiled
 * into the section "model/<name>" in the layout of src/pack/clm_int.h.
 *
 * What is held here, each a build failure with the file and the line (docs/DESIGN.md):
 * every symbol used is declared (features, vocabularies and their symbols, sets,
 * shapes, anchors, records, tables, tracks); every feature the model names exists in the engine's
 * lists with the kind and the vocabulary the model assumes; totality (a tree has both branches of
 * every test, a vocabulary of sounds or phonemes knows every one the inventory has, a table has a
 * row for every member of the vocabulary that keys it); ranges (record values within 16 bits,
 * durations not negative, at most CLARUS_CLM_SHAPE_MAX points in a shape); the "#: output" lines of
 * a measured model against what the model really spends; and the model's own check lines,
 * through the evaluator the engine will run.
 *
 * Grammar: docs/FORMATS.md.
 */
#include <stdlib.h>
#include <string.h>

#include "dc_select.h"
#include "dc_accent.h"

/* The least N of ground=supportN that admits a tree over the quarter (docs/FORMATS.md section 2). */
#define SUPPORT_LEAST 25

/* ---- what a model's text declares ------------------------------------------------------------ */

typedef struct entry {
    const void *key;
    size_t      bytes;
    int         id;
} entry;

typedef struct nmap {               /* names or binary values to numbers, open addressing */
    entry      *slots;
    unsigned    cap, n;
} nmap;

typedef struct vocab {
    const char *name;
    int         domain;             /* clarus_feat_domain */
    const char *column;             /* a vocabulary "code:COLUMN" is held to the codes of COLUMN */
    dc_sym     *sym;
    bool       *special;            /* a value outside the inventory: the edge of a stretch ... */
    int         nsym, cap;
    int         line;
} vocab;

typedef struct feature {            /* a `uses` line */
    const char *name;
    int         set, pos, kind;
    vocab      *voc;
    int         line;
    bool        read;               /* a test or a table's key reads it */
} feature;

typedef struct setdef {
    const char *name;
    vocab      *voc;
    int32_t    *val;
    int         n, cap, line;
    int         index;              /* in the compiled model; -1 until a test uses the set */
} setdef;

typedef struct shapedef {
    const char   *name;
    clarus_clm_tform tf[CLARUS_CLM_SHAPE_MAX];
    int           n, line;
    bool          used;
} shapedef;

typedef struct record {
    const char *name;
    int16_t    *val;
    int         n, line;
    int         index;              /* its row in the compiled model; -1 until a leaf names it */
    int         tree;               /* the last tree a leaf of which named it */
} record;

typedef struct pooldef {
    const char *name;
    bool        shaped;
    vocab      *voc;
    record     *rec;
    int         nrec, cap, line;
    nmap        by_name, by_value;
} pooldef;

typedef struct tabledef {
    const char *name;
    int         unit, set;          /* set -1: not keyed by features */
    feature    *f1, *f2;
    bool        two;                /* it has column keys */
    int32_t    *rowkey, *colkey, *val;      /* val: nrow * ncol, in the order the rows were read */
    int        *row_line;
    int         nrow, caprow, ncol, line;
} tabledef;

enum { OUT_TREE, OUT_TABLE, OUT_FORM };

/* How a node says how deep it lies (docs/FORMATS.md 5.3): by a run of `|` words, one for each
   level, by one word `|N` that says the level, or not at all. A tree is written in one of the
   three, the second node (the first has no depth to give) saying which. */
enum { DS_UNSET = -1, DS_NONE = 0, DS_BARS, DS_NUMBER };

typedef struct outdef {
    const char *name;
    int         what;               /* OUT_* */
    int         line;
    /* tree */
    int         set, type;          /* type: CLM_O_TREE_INT or CLM_O_TREE_REC */
    int         unit;
    pooldef    *pool;
    int         first, nnode, nleaf, nrecord;
    const dc_setting *setting;     /* replacement from a measured rule file */
    dc_select *select;             /* ordered record or duration rules */
    const dc_accent *accent;       /* one ordered program for this target */
    int         depth_style;        /* DS_*: how the nodes after the first give their depth; DS_UNSET
                                       until the second node says */
    /* table */
    tabledef   *table;
    int         table_index;
    /* form */
    int         first_step, nstep, nargs;
    bool        described;          /* a "#: output" line speaks of it */
} outdef;

typedef struct checkdef {
    int      out, line;
    int32_t *in;                    /* pairs (position, value), or a form's inputs */
    int      n;
    int32_t  want;                  /* the integer; or the record's place in its pool */
    uint32_t entry;
} checkdef;

typedef struct model {
    clarus_datac      *dc;
    clarus_datac_file *f;
    bool          inline_rows; /* Fixture maps can carry literal answers on the same line. */
    bool          layout;      /* Source contains diagnostic indices and no tree predictions. */
    const char     *name;
    vocab          *voc;      int nvoc, capvoc;
    feature        *feat;     int nfeat, capfeat;
    setdef         *set;      int nset, capset;      nmap set_by_name;
    shapedef       *shape;    int nshape, capshape;  nmap shape_by_name, shape_by_value;
    pooldef        *pool;     int npool, cappool;
    tabledef       *table;    int ntable, captable;
    outdef         *out;      int nout, capout;      nmap out_by_name;
    checkdef       *check;    int ncheck, capcheck;
    clm_node       *node;     int nnode, capnode;
    int            *node_line;
    int            *node_depth;
    clm_step       *step;     int nstep, capstep;
    int             nsetused;
    int            *set_order;                      /* original declaration by diagnostic set ID */
    char          **word;                           /* room for the words of the longest line */
} model;

#define ERR(m, line, ...) clarus_datac_error((m)->dc, (m)->f, (line), __VA_ARGS__)

/* Room for one more element of an array that lives in the run's memory. */
static void *more(clarus_datac *dc, void *old, int n, int *cap, size_t elem)
{
    void *p;

    if (n < *cap)
        return old;
    *cap = *cap * 2 + 16;
    p = clarus_datac_alloc(dc, (size_t)*cap * elem);
    if (n > 0)
        memcpy(p, old, (size_t)n * elem);
    return p;
}
#define MORE(m, arr, n, cap) ((arr) = more((m)->dc, (arr), (n), &(cap), sizeof *(arr)))

/* Both names and binary keys live in the run's arena. Shapes can
   move as the array grows but the original coordinates stay intact. */
static entry *map_slot(const nmap *map, const void *key, size_t bytes)
{
    uint32_t hash = clarus_pack_hash(key, bytes, CLARUS_FNV_SEED);
    for (unsigned i = hash & (map->cap - 1);; i = (i + 1) & (map->cap - 1)) {
        entry *e = &map->slots[i];
        if (!e->key || (e->bytes == bytes && !memcmp(e->key, key, bytes)))
            return e;
    }
}

static int map_get(const nmap *map, const void *key, size_t bytes)
{
    if (!map->cap)
        return -1;
    const entry *e = map_slot(map, key, bytes);
    return e->key ? e->id : -1;
}

static void map_put(clarus_datac *dc, nmap *map, const void *key, size_t bytes, int id)
{
    if ((map->n + 1) * 2 > map->cap) {
        nmap old = *map;
        map->cap = old.cap ? old.cap * 2 : 64;
        map->slots = clarus_datac_alloc(dc, (size_t)map->cap * sizeof *map->slots);
        for (unsigned i = 0; i < old.cap; i++) {
            const entry *e = &old.slots[i];
            if (e->key)
                *map_slot(map, e->key, e->bytes) = *e;
        }
    }
    entry *e = map_slot(map, key, bytes);
    if (!e->key) {
        *e = (entry){ key, bytes, id };
        map->n++;
    }
}

static int nmap_get(const nmap *map, const char *key)
{
    return map_get(map, key, strlen(key));
}

static void nmap_put(clarus_datac *dc, nmap *map, const char *key, int val)
{
    map_put(dc, map, key, strlen(key), val);
}

/* ---- symbols and numbers --------------------------------------------------------------------- */

static vocab *vocab_find(model *m, const char *name)
{
    for (int i = 0; i < m->nvoc; i++)
        if (strcmp(m->voc[i].name, name) == 0)
            return &m->voc[i];
    return NULL;
}

static bool int32_of(const char *s, int32_t *out)
{
    long long v;

    if (!clarus_datac_int(s, INT32_MIN, INT32_MAX, &v))
        return false;
    *out = (int32_t)v;
    return true;
}

/* A value of a feature: a symbol of its vocabulary, or a whole number. A symbol is looked for
   first, so a vocabulary may have symbols that look like numbers. */
static bool value_of(const vocab *v, const char *token, int32_t *out)
{
    if (v != NULL) {
        uint8_t name[64];
        int len = clarus_datac_unescape(token, name, sizeof name);

        if (len > 0)
            for (int i = 0; i < v->nsym; i++)
                if (strcmp(v->sym[i].name, (const char *)name) == 0) {
                    *out = v->sym[i].value;
                    return true;
                }
    }
    return int32_of(token, out);
}

static feature *feature_find(model *m, int set, const char *name)
{
    for (int i = 0; i < m->nfeat; i++)
        if (m->feat[i].set == set && strcmp(m->feat[i].name, name) == 0)
            return &m->feat[i];
    return NULL;
}

/* A feature a tree or a table of feature set `set` reads; reports and answers NULL if the model
   has not said that it uses it. */
static feature *feature_read(model *m, int line, int set, const char *name)
{
    feature *ft = feature_find(m, set, name);

    if (ft == NULL)
        ERR(m, line, "feature '%s' of set '%s' is read here and no 'uses' line names it", name,
            clarus_featset_name(set));
    else
        ft->read = true;
    return ft;
}

/* ---- vocab, special, uses, set, shape -------------------------------------------------------- */

static void vocab_symbols(model *m, int line, vocab *v, char **w, int n, bool special)
{
    clarus_datac *dc = m->dc;

    for (int i = 0; i < n; i++) {
        char *eq = strrchr(w[i], '=');
        uint8_t name[64];
        int32_t value;
        int len, id;

        if (eq == NULL || eq == w[i]) {
            ERR(m, line, "'%s' is not SYMBOL=NUMBER", w[i]);
            continue;
        }
        *eq = '\0';
        len = clarus_datac_unescape(w[i], name, sizeof name);
        if (len < 1 || !int32_of(eq + 1, &value)) {
            ERR(m, line, "'%s=%s' is not SYMBOL=NUMBER", w[i], eq + 1);
            continue;
        }
        for (int k = 0; k < v->nsym; k++)
            if (strcmp(v->sym[k].name, (const char *)name) == 0 || v->sym[k].value == value) {
                ERR(m, line, "vocabulary '%s' already has the symbol '%s' or the number %d", v->name,
                    w[i], (int)value);
                len = 0;
                break;
            }
        if (len == 0)
            continue;
        /* What the model assumes of the language's own tables is held to them here. */
        if (!special && (v->domain == CLARUS_FD_SOUND || v->domain == CLARUS_FD_PHONEME)) {
            id = v->domain == CLARUS_FD_SOUND ? clarus_datac_sound(dc, name, (size_t)len)
                                           : clarus_datac_phoneme(dc, name, (size_t)len);
            if (id < 0) {
                ERR(m, line, "%s '%s' is not declared in the inventory", dc_domain_name(v->domain), w[i]);
                continue;
            }
            if (id != value) {
                ERR(m, line, "%s '%s' is number %d in the inventory; the model assumes %d: it was "
                    "fitted against another inventory", dc_domain_name(v->domain), w[i], id, (int)value);
                continue;
            }
        }
        if (!special && v->column != NULL) {
            int32_t number;

            if (!clarus_datac_code(dc, v->column, (const char *)name, &number)) {
                ERR(m, line, "category '%s' of column '%s' is not in the language's codes", w[i], v->column);
                continue;
            }
            if (number != value) {
                ERR(m, line, "category '%s' of column '%s' is %d in the language's codes; the model "
                    "assumes %d", w[i], v->column, (int)number, (int)value);
                continue;
            }
        }
        if (v->nsym >= v->cap) {
            int cap = v->cap;

            v->sym = more(dc, v->sym, v->nsym, &cap, sizeof *v->sym);
            cap = v->cap;
            v->special = more(dc, v->special, v->nsym, &cap, sizeof *v->special);
            v->cap = cap;
        }
        v->sym[v->nsym].name = clarus_datac_strdup(dc, (const char *)name);
        v->sym[v->nsym].value = value;
        v->special[v->nsym] = special;
        v->nsym++;
    }
}

/* vocab NAME DOMAIN[:COLUMN] SYMBOL=NUMBER ...   (said again, it adds symbols) */
static void st_vocab(model *m, int line, char **w, int n)
{
    vocab *v;
    char *colon;
    int domain;

    if (n < 3) {
        ERR(m, line, "'vocab' is followed by a name, a vocabulary of the engine, and SYMBOL=NUMBER pairs");
        return;
    }
    colon = strchr(w[2], ':');
    if (colon != NULL)
        *colon++ = '\0';
    domain = dc_domain_find(w[2]);
    if (domain <= CLARUS_FD_NONE || (colon != NULL && (domain != CLARUS_FD_CODE || *colon == '\0'))) {
        ERR(m, line, "'%s' is not a vocabulary of the engine's feature lists", w[2]);
        return;
    }
    v = vocab_find(m, w[1]);
    if (v == NULL) {
        MORE(m, m->voc, m->nvoc, m->capvoc);
        v = &m->voc[m->nvoc++];
        memset(v, 0, sizeof *v);
        v->name = w[1];
        v->domain = domain;
        v->column = colon;
        v->line = line;
        if ((domain == CLARUS_FD_SOUND || domain == CLARUS_FD_PHONEME) && !m->dc->has_inventory)
            ERR(m, line, "a vocabulary of %ss is held to the inventory, and no file of kind inventory "
                "was given", w[2]);
    } else if (v->domain != domain ||
               (colon == NULL) != (v->column == NULL) || (colon != NULL && strcmp(colon, v->column) != 0)) {
        ERR(m, line, "vocabulary '%s' was declared over another vocabulary of the engine on line %d",
            w[1], v->line);
        return;
    }
    vocab_symbols(m, line, v, w + 3, n - 3, false);
}

/* special NAME SYMBOL=NUMBER ...   values the language's own tables do not hold */
static void st_special(model *m, int line, char **w, int n)
{
    vocab *v = n >= 2 ? vocab_find(m, w[1]) : NULL;

    if (v == NULL) {
        ERR(m, line, "'special' is followed by a vocabulary declared above and SYMBOL=NUMBER pairs");
        return;
    }
    vocab_symbols(m, line, v, w + 2, n - 2, true);
}

/* uses SET FEATURE int   |   uses SET FEATURE cat VOCAB */
static void st_uses(model *m, int line, char **w, int n)
{
    clarus_datac *dc = m->dc;
    clarus_clm_feat have;
    feature *ft;
    vocab *v = NULL;
    int set, pos, kind;

    if (!((n == 4 && strcmp(w[3], "int") == 0) || (n == 5 && strcmp(w[3], "cat") == 0))) {
        ERR(m, line, "'uses' is followed by a feature set, a feature, and 'int' or 'cat VOCAB'");
        return;
    }
    kind = n == 4 ? CLARUS_FK_INT : CLARUS_FK_CAT;
    set = dc_set_find(w[1]);
    if (set < 0) {
        ERR(m, line, "'%s' is not a feature set of the engine", w[1]);
        return;
    }
    if (kind == CLARUS_FK_CAT && (v = vocab_find(m, w[4])) == NULL) {
        ERR(m, line, "vocabulary '%s' is not declared", w[4]);
        return;
    }
    if (feature_find(m, set, w[2]) != NULL) {
        ERR(m, line, "feature '%s' of set '%s' is listed twice", w[2], w[1]);
        return;
    }
    pos = dc_feat_find(dc, set, w[2]);
    if (pos < 0) {
        ERR(m, line, "the model reads feature '%s' of set '%s', which the engine's lists do not have",
            w[2], w[1]);
        return;
    }
    clarus_datac_schema(dc, set, pos, &have);
    if (have.kind != kind) {
        ERR(m, line, "feature '%s' of set '%s' is %s in the engine's lists; the model assumes %s",
            w[2], w[1], have.kind == CLARUS_FK_INT ? "an integer" : "a category",
            kind == CLARUS_FK_INT ? "an integer" : "a category");
        return;
    }
    if (kind == CLARUS_FK_CAT && have.domain != v->domain) {
        ERR(m, line, "feature '%s' of set '%s' has the vocabulary '%s' in the engine's lists; the "
            "model assumes '%s'", w[2], w[1],
            dc_domain_name(have.domain) != NULL ? dc_domain_name(have.domain) : "?",
            dc_domain_name(v->domain));
        return;
    }
    if (pos >= CLARUS_CLM_POS_MAX || set >= CLARUS_CLM_SETS) {
        ERR(m, line, "feature '%s' stands beyond what a model can read (position %d)", w[2], pos);
        return;
    }
    MORE(m, m->feat, m->nfeat, m->capfeat);
    ft = &m->feat[m->nfeat++];
    memset(ft, 0, sizeof *ft);
    ft->name = w[2];
    ft->set = set;
    ft->pos = pos;
    ft->kind = kind;
    ft->voc = v;
    ft->line = line;
}

/* set NAME VOCAB MEMBER ...   (said again, it adds members) */
static void st_set(model *m, int line, char **w, int n)
{
    vocab *v = n >= 3 ? vocab_find(m, w[2]) : NULL;
    setdef *s;
    int at;

    if (v == NULL) {
        ERR(m, line, "'set' is followed by a name, a vocabulary declared above, and its members");
        return;
    }
    at = nmap_get(&m->set_by_name, w[1]);
    if (at < 0) {
        MORE(m, m->set, m->nset, m->capset);
        s = &m->set[m->nset];
        memset(s, 0, sizeof *s);
        s->name = w[1];
        s->voc = v;
        s->line = line;
        s->index = -1;
        nmap_put(m->dc, &m->set_by_name, s->name, m->nset++);
    } else {
        s = &m->set[at];
        if (s->voc != v) {
            ERR(m, line, "set '%s' was declared over vocabulary '%s' on line %d", w[1], s->voc->name, s->line);
            return;
        }
        if (s->index >= 0) {
            ERR(m, line, "set '%s' has been tested already (a set is complete before a tree uses it)", w[1]);
            return;
        }
    }
    for (int i = 3; i < n; i++) {
        int32_t value;
        bool twice = false;

        if (!value_of(v, w[i], &value)) {
            ERR(m, line, "'%s' is neither a symbol of vocabulary '%s' nor a number", w[i], v->name);
            continue;
        }
        for (int k = 0; k < s->n; k++)
            twice = twice || s->val[k] == value;
        if (twice) {
            ERR(m, line, "'%s' is in set '%s' already", w[i], s->name);
            continue;
        }
        MORE(m, s->val, s->n, s->cap);
        s->val[s->n++] = value;
    }
}

/* One time form: A, A+N, A-N, A>B@NUM/DEN, A>B@NUM/DEN+N, A>B@NUM/DEN-N: anchor A, moved the
   fraction NUM/DEN of the way to anchor B (truncated toward zero), then N milliseconds on. */
bool dc_time_form(clarus_datac *dc, const clarus_datac_file *f, int line, char *text, clarus_clm_tform *tf)
{
    char *to = strchr(text, '>'), *at = NULL, *slash = NULL, *off;
    long long v, num = 0, den = 1;
    int a, b;

    memset(tf, 0, sizeof *tf);
    if (to != NULL) {
        *to++ = '\0';
        at = strchr(to, '@');
        if (at == NULL) {
            clarus_datac_error(dc, f, line, "a time form that goes towards a second anchor says how far: A>B@NUM/DEN");
            return false;
        }
        *at++ = '\0';
    }
    off = (at != NULL ? at : text) + strcspn(at != NULL ? at : text, "+-");
    if (*off != '\0') {
        if (!clarus_datac_int(*off == '+' ? off + 1 : off, INT32_MIN, INT32_MAX, &v) ||
            off[1] == '+' || off[1] == '-') {
            clarus_datac_error(dc, f, line, "'%s' is not an offset in milliseconds", off);
            return false;
        }
        tf->offset = (int32_t)v;
        *off = '\0';
    }
    a = clarus_clm_anchor_find(text);
    b = to != NULL ? clarus_clm_anchor_find(to) : a;
    if (a < 0 || b < 0) {
        clarus_datac_error(dc, f, line, "'%s' is not an anchor (src/pack/clm.h, clarus_anchor)", a < 0 ? text : to);
        return false;
    }
    if (at != NULL) {
        slash = strchr(at, '/');
        if (slash != NULL)
            *slash++ = '\0';
        if (slash == NULL || !clarus_datac_int(slash, 1, CLARUS_CLM_DEN_MAX, &den) ||
            !clarus_datac_int(at, 0, den, &num) || at[0] == '+' || at[0] == '-' || slash[0] == '+') {
            clarus_datac_error(dc, f, line, "the way from one anchor to the other is a fraction NUM/DEN with DEN from 1 to "
                "%d and NUM from 0 to DEN: '%s%s%s' is not one", CLARUS_CLM_DEN_MAX, at,
                slash != NULL ? "/" : "", slash != NULL ? slash : "");
            return false;
        }
    }
    /* A form that does not move from its first anchor names no second one: one way to write it. */
    tf->a = (uint8_t)a;
    tf->num = (uint8_t)num;
    tf->den = num != 0 ? (uint8_t)den : 1;
    tf->b = num != 0 ? (uint8_t)b : (uint8_t)a;
    return true;
}

/* shape NAME TIMEFORM ... */
static void st_shape(model *m, int line, char **w, int n)
{
    shapedef *s;

    if (n < 2) {
        ERR(m, line, "'shape' is followed by a name and its time forms");
        return;
    }
    if (nmap_get(&m->shape_by_name, w[1]) >= 0) {
        ERR(m, line, "shape '%s' is declared twice", w[1]);
        return;
    }
    if (n - 2 > CLARUS_CLM_SHAPE_MAX) {
        ERR(m, line, "shape '%s' has %d points; a track writes at most %d for one segment", w[1], n - 2,
            CLARUS_CLM_SHAPE_MAX);
        return;
    }
    MORE(m, m->shape, m->nshape, m->capshape);
    s = &m->shape[m->nshape];
    memset(s, 0, sizeof *s);
    s->name = w[1];
    s->line = line;
    for (int i = 2; i < n; i++)
        if (dc_time_form(m->dc, m->f, line, w[i], &s->tf[s->n]))
            s->n++;
    nmap_put(m->dc, &m->shape_by_name, s->name, m->nshape++);
}

/* ---- pools ----------------------------------------------------------------------------------- */

/* pool NAME shaped   |   pool NAME plain [VOCAB]      then records, then `end` */
static pooldef *st_pool(model *m, int line, char **w, int n)
{
    pooldef *p;
    vocab *v = NULL;
    bool shaped = n >= 3 && strcmp(w[2], "shaped") == 0;

    if (!(n == 3 && shaped) && !((n == 3 || n == 4) && strcmp(w[2], "plain") == 0)) {
        ERR(m, line, "'pool' is followed by a name and 'shaped', or 'plain' and perhaps a vocabulary");
        return NULL;
    }
    if (n == 4 && (v = vocab_find(m, w[3])) == NULL) {
        ERR(m, line, "vocabulary '%s' is not declared", w[3]);
        return NULL;
    }
    for (int i = 0; i < m->npool; i++)
        if (strcmp(m->pool[i].name, w[1]) == 0) {
            ERR(m, line, "pool '%s' is declared twice", w[1]);
            return NULL;
        }
    MORE(m, m->pool, m->npool, m->cappool);
    p = &m->pool[m->npool++];
    memset(p, 0, sizeof *p);
    p->name = w[1];
    p->shaped = shaped;
    p->voc = v;
    p->line = line;
    return p;
}

/* rec NAME SHAPE VALUE ...   in a shaped pool;   rec NAME VALUE ...   in a plain one */
static void st_rec(model *m, int line, pooldef *p, char **w, int n)
{
    record *r;
    int first = p->shaped ? 3 : 2, shape = -1;
    int16_t *val;

    if (n < first) {
        ERR(m, line, p->shaped ? "'rec' is followed by a name, a shape, and a value for each point of it"
                               : "'rec' is followed by a name and its values");
        return;
    }
    if (nmap_get(&p->by_name, w[1]) >= 0) {
        ERR(m, line, "record '%s' is declared twice in pool '%s'", w[1], p->name);
        return;
    }
    if (p->shaped) {
        shape = nmap_get(&m->shape_by_name, w[2]);
        if (shape < 0) {
            ERR(m, line, "shape '%s' is not declared", w[2]);
            return;
        }
        if (n - first != m->shape[shape].n) {
            ERR(m, line, "shape '%s' has %d points and the record gives %d values", w[2],
                m->shape[shape].n, n - first);
            return;
        }
        m->shape[shape].used = true;
    }
    val = clarus_datac_alloc(m->dc, (size_t)(n - first + 1) * sizeof *val);
    if (p->shaped)
        val[0] = (int16_t)shape;
    for (int i = first; i < n; i++) {
        int32_t v;

        if (!value_of(p->voc, w[i], &v)) {
            ERR(m, line, "'%s' is not a %s", w[i], p->voc != NULL ? "symbol of the pool's vocabulary "
                "or a number" : "number");
            return;
        }
        if (v < INT16_MIN || v > INT16_MAX) {
            ERR(m, line, "value %d of record '%s' does not fit in 16 bits", (int)v, w[1]);
            return;
        }
        val[i - first + (p->shaped ? 1 : 0)] = (int16_t)v;
    }
    MORE(m, p->rec, p->nrec, p->cap);
    r = &p->rec[p->nrec];
    r->name = w[1];
    r->val = val;
    r->n = n - first + (p->shaped ? 1 : 0);
    r->line = line;
    r->index = -1;
    r->tree = -1;
    nmap_put(m->dc, &p->by_name, r->name, p->nrec++);
}

/* ---- outputs --------------------------------------------------------------------------------- */

static outdef *output_new(model *m, int line, const char *name, int what)
{
    outdef *o;

    if (nmap_get(&m->out_by_name, name) >= 0) {
        ERR(m, line, "output '%s' is defined twice", name);
        return NULL;
    }
    MORE(m, m->out, m->nout, m->capout);
    o = &m->out[m->nout];
    memset(o, 0, sizeof *o);
    o->name = name;
    o->what = what;
    o->line = line;
    o->set = -1;
    nmap_put(m->dc, &m->out_by_name, name, m->nout++);
    return o;
}

static bool unit_of(const char *s, int *unit)
{
    if (strcmp(s, "int") == 0)
        *unit = CLM_U_INT;
    else if (strcmp(s, "ms") == 0)
        *unit = CLM_U_MS;
    else
        return false;
    return true;
}

/* tree NAME SET int|ms [track]   |   tree NAME SET record POOL [track]     then nodes, then `end` */
static outdef *st_tree(model *m, int line, char **w, int n)
{
    outdef *o;
    pooldef *pool = NULL;
    int set, unit = CLM_U_INT, rest;
    bool rec = n >= 4 && strcmp(w[3], "record") == 0;

    rest = rec ? 5 : 4;
    if (n < rest || n > rest + 1 || (n == rest + 1 && strcmp(w[rest], "track") != 0) ||
        (!rec && !unit_of(w[3], &unit))) {
        ERR(m, line, "'tree' is followed by a name, a feature set, and 'int', 'ms' or 'record POOL'; "
            "then perhaps 'track'");
        return NULL;
    }
    set = dc_set_find(w[2]);
    if (set < 0) {
        ERR(m, line, "'%s' is not a feature set of the engine", w[2]);
        return NULL;
    }
    if (rec) {
        for (int i = 0; i < m->npool; i++)
            if (strcmp(m->pool[i].name, w[4]) == 0)
                pool = &m->pool[i];
        if (pool == NULL) {
            ERR(m, line, "pool '%s' is not declared", w[4]);
            return NULL;
        }
    }
    if (n == rest + 1 && (dc_frame_find(w[1]) < 0 || !dc_frame_driven(dc_frame_find(w[1])))) {
        ERR(m, line, "'%s' is not a track: the tree is marked as a track's and no track has that name", w[1]);
        return NULL;
    }
    o = output_new(m, line, w[1], OUT_TREE);
    if (o == NULL)
        return NULL;
    o->set = set;
    o->depth_style = DS_UNSET;
    o->type = rec ? CLM_O_TREE_REC : CLM_O_TREE_INT;
    o->unit = unit;
    o->pool = pool;
    o->first = m->nnode;
    return o;
}

static const char *const depth_style_name[] = { "no depth", "bars", "a number |N" };

/* The words of the node's depth: how many there are, the style they are in, and the depth they
   say. A word that begins `|` and goes on is a number and nothing else; the digits are 1 to 9, and
   a number begins with no nought unless it is nought (the form has one spelling a depth). */
static int depth_marker(char **w, int n, int *style, int *depth, bool *bad)
{
    int bars = 0;

    *style = DS_NONE;
    *depth = 0;
    *bad = false;
    if (n > 0 && w[0][0] == '|' && w[0][1] != '\0') {
        size_t len = strlen(w[0] + 1);

        *style = DS_NUMBER;
        for (size_t k = 1; k <= len; k++)
            if (w[0][k] < '0' || w[0][k] > '9')
                *bad = true;
        if (len > 9 || (len > 1 && w[0][1] == '0'))
            *bad = true;
        if (!*bad)
            *depth = atoi(w[0] + 1);
        return 1;
    }
    while (bars < n && strcmp(w[bars], "|") == 0)
        bars++;
    *style = bars != 0 ? DS_BARS : DS_NONE;
    *depth = bars;
    return bars;
}

/* Layouts append predicates and numbered results in row order. Only
   legacy model inputs carry branch targets or explicit source depths. */
static clm_node *append_token(model *m, int line, outdef *o)
{
    int at = m->nnode;
    if (m->nnode >= m->capnode) {
        int cap = m->capnode, cap2 = m->capnode;
        m->node_line = more(m->dc, m->node_line, m->nnode, &cap, sizeof *m->node_line);
        if (!m->layout)
            m->node_depth = more(m->dc, m->node_depth, m->nnode, &cap2, sizeof *m->node_depth);
    }
    MORE(m, m->node, m->nnode, m->capnode);
    clm_node *nd = &m->node[at];
    memset(nd, 0, sizeof *nd);
    m->node_line[at] = line;
    m->nnode++;
    o->nnode++;

    return nd;
}

static void bind_token(model *m, int line, outdef *o, clm_node *nd, char **w, int n)
{
    if (m->layout && !n) {
        /* Ordinal only. There is no value to bind until the rule is compiled. */
        nd->op = CLM_N_LEAF;
        nd->no = (uint32_t)o->nleaf++;
        return;
    }
    if (n == 2 && strcmp(w[0], "=") == 0) {
        nd->op = CLM_N_LEAF;
        nd->no = (uint32_t)o->nleaf++;
        if (o->type == CLM_O_TREE_REC) {
            int r = nmap_get(&o->pool->by_name, w[1]);

            if (r < 0) {
                ERR(m, line, "record '%s' is not in pool '%s'", w[1], o->pool->name);
                return;
            }
            nd->arg = r;                            /* its place in the pool, for now */
            if (o->pool->rec[r].tree != (int)(o - m->out)) {
                o->pool->rec[r].tree = (int)(o - m->out);
                o->nrecord++;
            }
        } else if (!int32_of(w[1], &nd->arg)) {
            ERR(m, line, "'%s' is not a whole number", w[1]);
        } else if (o->unit == CLM_U_MS && nd->arg < 0) {
            ERR(m, line, "a duration is not negative, and this leaf is %d", (int)nd->arg);
        }
        return;
    }
    if (n == 4 && strcmp(w[0], "?") == 0) {
        feature *ft = feature_read(m, line, o->set, w[1]);

        nd->op = CLM_N_EQ;                          /* a test, whatever else is wrong with it */
        if (ft == NULL)
            return;
        nd->feat = (uint16_t)ft->pos;
        if (strcmp(w[2], "in") == 0) {
            int s = nmap_get(&m->set_by_name, w[3]);

            nd->op = CLM_N_IN;
            if (s < 0) {
                ERR(m, line, "set '%s' is not declared", w[3]);
            } else if (ft->kind != CLARUS_FK_CAT || m->set[s].voc != ft->voc) {
                ERR(m, line, "set '%s' is over vocabulary '%s', and feature '%s' %s", w[3],
                    m->set[s].voc->name, w[1], ft->kind == CLARUS_FK_CAT ? "has another" : "is an integer");
            } else {
                if (m->set[s].index < 0)
                    m->set[s].index = m->nsetused++;
                nd->arg = m->set[s].index;
            }
        } else if (strcmp(w[2], "<") == 0) {
            nd->op = CLM_N_LT;
            if (ft->kind != CLARUS_FK_INT)
                ERR(m, line, "feature '%s' is a category: it is tested with 'in' or 'is', not '<'", w[1]);
            else if (!int32_of(w[3], &nd->arg))
                ERR(m, line, "'%s' is not a whole number", w[3]);
        } else if (strcmp(w[2], "is") == 0) {
            if (!value_of(ft->voc, w[3], &nd->arg))
                ERR(m, line, "'%s' is neither a symbol of the feature's vocabulary nor a number", w[3]);
        } else {
            ERR(m, line, "a test is 'in SET', '< NUMBER' or 'is VALUE'");
        }
        return;
    }
    ERR(m, line, "a node is '? FEATURE in SET', '? FEATURE < NUMBER', '? FEATURE is VALUE' or '= VALUE'");
    nd->op = CLM_N_LEAF;
    nd->no = (uint32_t)o->nleaf++;
}

/* One node of a tree in pre-order:  [DEPTH] ? FEATURE in SET  |  ? FEATURE < N  |  ? FEATURE is V
   |  = VALUE.  The depth, where the tree gives it, is held to where the order puts it; where it
   does not, the order is all there is, and it is enough: a test has both its branches, so the
   shape of a tree is fixed by the sequence of its nodes. `pending` is the stack of tests whose
   second branch has not begun. */
static void st_node(model *m, int line, outdef *o, char **w, int n, int **pending, int *npending,
                    int *cappending, bool *broken)
{
    int depth, style, want = 0, at = m->nnode;
    bool malformed;
    int words = depth_marker(w, n, &style, &depth, &malformed);

    w += words;
    n -= words;
    if (o->nnode > 0) {
        const clm_node *prev = &m->node[at - 1];

        if (prev->op != CLM_N_LEAF) {
            want = m->node_depth[at - 1] + 1;       /* the branch taken when the test holds */
        } else if (*npending == 0) {
            if (!*broken)
                ERR(m, line, "the tree is complete above; this node has no place in it");
            *broken = true;
            return;
        } else {
            int test = (*pending)[--*npending];

            want = m->node_depth[test] + 1;         /* the branch taken when it does not */
        }
    }
    if (malformed && !*broken) {
        ERR(m, line, "a depth is written as one word |N, N a whole number without a leading nought");
        *broken = true;
    }
    if (o->nnode == 1)
        o->depth_style = style;                     /* the second node says how the tree is written */
    if (o->nnode == 0 ? style == DS_BARS : style != o->depth_style) {
        if (!*broken)
            ERR(m, line, o->nnode == 0 ? "the first node of a tree is at depth 0: it is written with "
                "no depth, or |0" : "this node gives its depth as %s, and the tree, from its second "
                "node on, as %s", depth_style_name[style], depth_style_name[o->depth_style]);
        *broken = true;
    } else if (style != DS_NONE && depth != want && !*broken) {
        ERR(m, line, "the node is written at depth %d and the order of the tree puts it at depth %d",
            depth, want);
        *broken = true;
    }
    clm_node *nd = append_token(m, line, o);
    m->node_depth[at] = want;
    if (n == 4 && !strcmp(w[0], "?")) {
        MORE(m, *pending, *npending, *cappending);
        (*pending)[(*npending)++] = at;
    }
    bind_token(m, line, o, nd, w, n);
}

/* There is one fallback after all the prefix guards have been consumed.
   A depth of -1 means that the fallback has already been numbered. */
static void map_row(model *m, int line, outdef *o, char **w, int n, int *depth)
{
    if (*depth < 0) {
        ERR(m, line, "entry after diagnostic fallback");
        return;
    }
    char *end = strstr(w[0], "..");
    if (end) {
        *end = 0;
        end += 2;
    }
    long long first, last;
    if (!clarus_datac_int(w[0], 0, INT32_MAX, &first) || first != o->nleaf ||
        !clarus_datac_int(end ? end : w[0], first, INT32_MAX - 1, &last) || last - first > CLM_STREAM) {
        ERR(m, line, "expected an entry or inclusive range starting at %d", o->nleaf);
        return;
    }
    char *value = NULL;
    if (m->inline_rows) {
        if (first != last || n < 3 || strcmp(w[n - 2], "->")) {
            ERR(m, line, "expected an ordinal, optional guards and -> VALUE");
            return;
        }
        value = w[n - 1];
        n -= 2;
    } else if (o->pool && !strcmp(o->pool->name, "law")) {
        if (n != 2 || last) {
            ERR(m, line, "an accent map needs entry 0 and its field group");
            return;
        }
        char *group[] = { "=", w[1] };
        bind_token(m, line, o, append_token(m, line, o), group, 2);
        *depth = -1;
        return;
    }
    for (int i = 1; i < n; i++) {
        char *sep = strpbrk(w[i], "@=<");
        if (!sep || sep == w[i] || !sep[1]) {
            ERR(m, line, "expected feature@set, feature=value or feature<limit");
            return;
        }
        char *op = *sep == '@' ? "in" : *sep == '=' ? "is" : "<";
        *sep++ = 0;
        char *step[] = { "?", w[i], op, sep };
        bind_token(m, line, o, append_token(m, line, o), step, 4);
        if (++*depth > CLM_STREAM) {
            ERR(m, line, "invalid diagnostic prefix or too many nested tests");
            return;
        }
    }
    if (last - first > *depth) {
        ERR(m, line, "diagnostic range runs past the fallback");
        return;
    }
    for (long long entry = first; entry <= last; entry++) {
        char *answer[] = { "=", value };
        bind_token(m, line, o, append_token(m, line, o), answer, value ? 2 : 0);
        --*depth;
    }
}

/* table NAME int|ms [by SET FEATURE [FEATURE]]     then `cols`, rows, `end` */
static outdef *st_table(model *m, int line, char **w, int n)
{
    outdef *o;
    tabledef *t;
    int unit, set = -1;
    feature *f1 = NULL, *f2 = NULL;

    if (!(n == 3 || ((n == 6 || n == 7) && strcmp(w[3], "by") == 0)) || !unit_of(w[2], &unit)) {
        ERR(m, line, "'table' is followed by a name and 'int' or 'ms'; then perhaps 'by', a feature "
            "set and one or two of its features");
        return NULL;
    }
    if (n > 3) {
        set = dc_set_find(w[4]);
        if (set < 0) {
            ERR(m, line, "'%s' is not a feature set of the engine", w[4]);
            return NULL;
        }
        f1 = feature_read(m, line, set, w[5]);
        f2 = n == 7 ? feature_read(m, line, set, w[6]) : NULL;
        if (f1 == NULL || (n == 7 && f2 == NULL))
            return NULL;
    }
    o = output_new(m, line, w[1], OUT_TABLE);
    if (o == NULL)
        return NULL;
    MORE(m, m->table, m->ntable, m->captable);
    t = &m->table[m->ntable];
    memset(t, 0, sizeof *t);
    t->name = w[1];
    t->unit = unit;
    t->set = set;
    t->f1 = f1;
    t->f2 = f2;
    t->two = f2 != NULL;
    t->ncol = 1;
    t->line = line;
    o->table_index = m->ntable++;
    o->unit = unit;
    o->set = set;
    return o;
}

static void st_table_line(model *m, int line, tabledef *t, char **w, int n)
{
    if (strcmp(w[0], "cols") == 0) {
        if (t->nrow > 0 || t->colkey != NULL || n < 2 || (t->set >= 0 && t->f2 == NULL)) {
            ERR(m, line, "'cols' names the keys of a table's second key, once, before its rows");
            return;
        }
        t->two = true;
        t->ncol = n - 1;
        t->colkey = clarus_datac_alloc(m->dc, (size_t)t->ncol * sizeof *t->colkey);
        for (int i = 0; i < t->ncol; i++) {
            if (!value_of(t->f2 != NULL ? t->f2->voc : NULL, w[i + 1], &t->colkey[i]))
                ERR(m, line, "'%s' is not a key", w[i + 1]);
            for (int k = 0; k < i; k++)
                if (t->colkey[k] == t->colkey[i])
                    ERR(m, line, "column key '%s' is given twice", w[i + 1]);
        }
        return;
    }
    if (strcmp(w[0], "row") != 0) {
        ERR(m, line, "a table holds 'cols' and 'row' lines");
        return;
    }
    if (t->f2 != NULL && t->colkey == NULL) {
        ERR(m, line, "a table with two keys names its columns ('cols') before its rows");
        return;
    }
    if (n != t->ncol + 2) {
        ERR(m, line, "a row is its key and %d value%s", t->ncol, t->ncol == 1 ? "" : "s");
        return;
    }
    if (t->nrow >= t->caprow) {
        int cap = t->caprow;

        t->rowkey = more(m->dc, t->rowkey, t->nrow, &cap, sizeof *t->rowkey);
        cap = t->caprow;
        t->row_line = more(m->dc, t->row_line, t->nrow, &cap, sizeof *t->row_line);
        cap = t->caprow;
        t->val = more(m->dc, t->val, t->nrow, &cap, (size_t)t->ncol * sizeof *t->val);
        t->caprow = cap;
    }
    if (!value_of(t->f1 != NULL ? t->f1->voc : NULL, w[1], &t->rowkey[t->nrow])) {
        ERR(m, line, "'%s' is not a key", w[1]);
        return;
    }
    for (int k = 0; k < t->nrow; k++)
        if (t->rowkey[k] == t->rowkey[t->nrow]) {
            ERR(m, line, "row key '%s' is given twice", w[1]);
            return;
        }
    for (int i = 0; i < t->ncol; i++) {
        int32_t *v = &t->val[(size_t)t->nrow * (size_t)t->ncol + (size_t)i];

        if (!int32_of(w[i + 2], v))
            ERR(m, line, "'%s' is not a whole number", w[i + 2]);
        else if (t->unit == CLM_U_MS && *v < 0)
            ERR(m, line, "a duration is not negative, and this cell is %d", (int)*v);
    }
    t->row_line[t->nrow++] = line;
}

/* Totality of a table: the vocabulary that keys it has a row (a column) for every member that
   the language's own tables know. */
static void table_total(model *m, const tabledef *t, const feature *ft, const int32_t *key, int nkey,
                        const char *what)
{
    /* A table of two keys whose columns were never named has been reported for that already. */
    if (ft == NULL || ft->voc == NULL || key == NULL)
        return;
    for (int i = 0; i < ft->voc->nsym; i++) {
        bool found = false;

        if (ft->voc->special[i])
            continue;
        for (int k = 0; k < nkey; k++)
            found = found || key[k] == ft->voc->sym[i].value;
        if (!found)
            ERR(m, t->line, "table '%s' has no %s for '%s' of vocabulary '%s': it must answer for every "
                "member", t->name, what, ft->voc->sym[i].name, ft->voc->name);
    }
}

static bool operand_of(model *m, int line, const outdef *o, const char *s, clm_opnd *op)
{
    long long v;

    memset(op, 0, sizeof *op);
    if (s[0] == '-' && (s[1] == 'x' || s[1] == '$')) {
        op->neg = 1;
        s++;
    }
    if (strcmp(s, "x") == 0) {
        op->kind = CLM_A_ACC;
    } else if (s[0] == '$' && clarus_datac_int(s + 1, 0, o->nargs - 1, &v) && s[1] != '-' && s[1] != '+') {
        op->kind = CLM_A_ARG;
        op->v = (int32_t)v;
    } else if (!op->neg && clarus_datac_int(s, INT32_MIN, INT32_MAX, &v)) {
        op->kind = CLM_A_CONST;
        op->v = (int32_t)v;
    } else {
        ERR(m, line, "'%s' is not an operand: a whole number, x (the running value) or $N (input N of "
            "the form's %d)", s, o->nargs);
        return false;
    }
    return true;
}

/* form NAME NARGS     then steps, then `end` */
static outdef *st_form(model *m, int line, char **w, int n)
{
    outdef *o;
    long long nargs;

    if (n != 3 || !clarus_datac_int(w[2], 0, CLARUS_CLM_ARGS_MAX, &nargs)) {
        ERR(m, line, "'form' is followed by a name and the number of its inputs, at most %d", CLARUS_CLM_ARGS_MAX);
        return NULL;
    }
    o = output_new(m, line, w[1], OUT_FORM);
    if (o == NULL)
        return NULL;
    o->nargs = (int)nargs;
    o->first_step = m->nstep;
    return o;
}

static void st_step(model *m, int line, outdef *o, char **w, int n)
{
    static const struct { const char *name; int op, nopnd; } prim[] = {
        { "scale", CLM_F_SCALE, 2 }, { "add", CLM_F_ADD, 1 }, { "clamp", CLM_F_CLAMP, 2 },
        { "select", CLM_F_SELECT, 4 }, { "dscale", CLM_F_DSCALE, 2 }
    };
    clm_step st;

    memset(&st, 0, sizeof st);
    if (o->nstep == CLARUS_CLM_STEPS_MAX) {
        ERR(m, line, "a form has at most %d steps", CLARUS_CLM_STEPS_MAX);
        return;
    }
    if (strcmp(w[0], "lookup") == 0) {
        int t = -1;

        for (int i = 0; n >= 2 && i < m->ntable; i++)
            if (strcmp(m->table[i].name, w[1]) == 0)
                t = i;
        if (t < 0) {
            ERR(m, line, "'lookup' is followed by a table declared above and its key or keys");
            return;
        }
        if (n != (m->table[t].two ? 4 : 3)) {
            ERR(m, line, "table '%s' has %s", w[1], m->table[t].two ? "two keys" : "one key");
            return;
        }
        st.op = CLM_F_LOOKUP;
        st.o[0].kind = CLM_A_TABLE;
        st.o[0].v = t;
        for (int i = 2; i < n; i++)
            if (!operand_of(m, line, o, w[i], &st.o[i - 1]))
                return;
    } else {
        int p = -1;

        for (int i = 0; i < (int)CLARUS_COUNT(prim); i++)
            if (strcmp(prim[i].name, w[0]) == 0)
                p = i;
        if (p < 0) {
            ERR(m, line, "'%s' is not a step of a form (scale, add, clamp, select, lookup, dscale)", w[0]);
            return;
        }
        if (n != prim[p].nopnd + 1) {
            ERR(m, line, "'%s' takes %d operand%s", w[0], prim[p].nopnd, prim[p].nopnd == 1 ? "" : "s");
            return;
        }
        st.op = (uint8_t)prim[p].op;
        for (int i = 0; i < prim[p].nopnd; i++)
            if (!operand_of(m, line, o, w[i + 1], &st.o[i]))
                return;
        if (st.op == CLM_F_SCALE && st.o[1].kind == CLM_A_CONST && st.o[1].v == 0) {
            ERR(m, line, "'scale' divides by its second operand, and it is 0");
            return;
        }
        if (st.op == CLM_F_DSCALE && (st.o[1].kind != CLM_A_CONST || st.o[1].neg || st.o[1].v < 0 ||
                                      st.o[1].v > 9)) {
            ERR(m, line, "'dscale' takes the power of ten as a written number from 0 to 9");
            return;
        }
        if (st.op == CLM_F_CLAMP && st.o[0].kind == CLM_A_CONST && st.o[1].kind == CLM_A_CONST &&
            st.o[0].v > st.o[1].v) {
            ERR(m, line, "'clamp' to an empty range: %d is above %d", (int)st.o[0].v, (int)st.o[1].v);
            return;
        }
    }
    MORE(m, m->step, m->nstep, m->capstep);
    m->step[m->nstep++] = st;
    o->nstep++;
}

/* check OUTPUT [NAME=VALUE ...] -> ANSWER [@ENTRY] */
static void st_check(model *m, int line, char **w, int n)
{
    checkdef *c;
    outdef *o;
    int out = n >= 2 ? nmap_get(&m->out_by_name, w[1]) : -1;
    int arrow = -1, nin = 0;
    int32_t *in;
    long long entry = -1;

    bool probe = !strcmp(w[0], "probe");
    if (probe) {
        arrow = n - (w[n - 1][0] == '@');
        if (out < 0 || arrow < 2 || m->out[out].what != OUT_TREE || !m->out[out].nleaf ||
            (arrow < n && !clarus_datac_int(w[arrow] + 1, 0, m->out[out].nleaf - 1, &entry))) {
            ERR(m, line, "a probe needs a map, inputs and an optional @entry");
            return;
        }
    } else {
        for (int i = 2; i < n; i++)
            if (strcmp(w[i], "->") == 0)
                arrow = i;
        if (out < 0 || (m->layout && m->out[out].what != OUT_FORM) ||
            arrow < 0 || arrow + 1 >= n || n > arrow + 3 ||
            (n == arrow + 3 && (w[arrow + 2][0] != '@' || !clarus_datac_int(w[arrow + 2] + 1, 0, 0x7FFFFFFF, &entry)))) {
            ERR(m, line, "'check' is followed by an output defined above, NAME=VALUE for its inputs, '->', "
                "the answer, and perhaps '@' and the entry it comes from");
            return;
        }
    }
    o = &m->out[out];
    in = clarus_datac_alloc(m->dc, (size_t)(2 * (arrow - 2) + 2) * sizeof *in);
    if (o->what == OUT_FORM) {
        bool *given = clarus_datac_alloc(m->dc, (size_t)o->nargs + 1);

        for (int i = 2; i < arrow; i++) {
            char *eq = strchr(w[i], '=');
            long long a;

            if (eq == NULL || w[i][0] != '$' || (*eq = '\0', !clarus_datac_int(w[i] + 1, 0, o->nargs - 1, &a)) ||
                given[a] || !int32_of(eq + 1, &in[a])) {
                ERR(m, line, "the inputs of form '%s' are $0 to $%d, each given once as $N=NUMBER", o->name,
                    o->nargs - 1);
                return;
            }
            given[a] = true;
            nin++;
        }
        if (nin != o->nargs) {
            ERR(m, line, "form '%s' has %d inputs and the check gives %d", o->name, o->nargs, nin);
            return;
        }
    } else {
        int set = o->what == OUT_TREE ? o->set : o->table->set;

        if (set < 0) {
            ERR(m, line, "table '%s' is not keyed by features: a form looks it up, and a check of the "
                "form checks it", o->name);
            return;
        }
        for (int i = 2; i < arrow; i++) {
            char *eq = strchr(w[i], '=');
            feature *ft;

            if (eq == NULL) {
                ERR(m, line, "'%s' is not FEATURE=VALUE", w[i]);
                return;
            }
            *eq = '\0';
            ft = feature_find(m, set, w[i]);
            if (ft == NULL) {
                ERR(m, line, "feature '%s' of set '%s' is not one the model uses", w[i], clarus_featset_name(set));
                return;
            }
            for (int k = 0; k < nin; k++)
                if (in[2 * k] == ft->pos) {
                    ERR(m, line, "feature '%s' is given twice", w[i]);
                    return;
                }
            in[2 * nin] = ft->pos;
            if (!value_of(ft->voc, eq + 1, &in[2 * nin + 1])) {
                ERR(m, line, "'%s' is not a value of feature '%s'", eq + 1, w[i]);
                return;
            }
            nin++;
        }
    }
    MORE(m, m->check, m->ncheck, m->capcheck);
    c = &m->check[m->ncheck];
    c->out = out;
    c->line = line;
    c->in = in;
    c->n = nin;
    c->entry = entry >= 0 ? (uint32_t)entry : CLM_NO_ENTRY;
    if (probe) {
        /* Only the ordinal is known. Binding supplies the expected result
           for the packed self-check, including deliberate rule edits. */
        c->want = m->node[o->first].op == CLM_N_LEAF ? m->node[o->first].arg : 0;
    } else if (o->what == OUT_TREE && o->type == CLM_O_TREE_REC) {
        int r = nmap_get(&o->pool->by_name, w[arrow + 1]);

        if (r < 0) {
            ERR(m, line, "record '%s' is not in pool '%s'", w[arrow + 1], o->pool->name);
            return;
        }
        c->want = r;
    } else if (!int32_of(w[arrow + 1], &c->want)) {
        ERR(m, line, "'%s' is not a whole number", w[arrow + 1]);
        return;
    }
    m->ncheck++;
}

/* ---- reading the file ------------------------------------------------------------------------ */

static void parse(model *m)
{
    clarus_datac_file *f = m->f;
    enum { TOP, IN_POOL, IN_TREE, IN_TABLE, IN_FORM, IN_SKIP } where = TOP;
    pooldef *pool = NULL;
    outdef *out = NULL;
    int *pending = NULL, npending = 0, cappending = 0, opened = 0;
    bool broken = false;
    size_t longest = 0;

    for (int j = 0; j < f->nline; j++)
        if (f->line[j].len > longest)
            longest = f->line[j].len;
    m->word = clarus_datac_alloc(m->dc, (longest / 2 + 2) * sizeof *m->word);

    for (int j = 0; j < f->nline; j++) {
        clarus_datac_line *l = &f->line[j];
        char **w = m->word;
        int n;

        if (clarus_datac_skip(l))
            continue;
        n = clarus_datac_words(l->text, w, (int)(longest / 2 + 2));
        if (n < 1)
            continue;
        if (where != TOP && strcmp(w[0], "end") == 0 && n == 1) {
            if (where == IN_TREE && (m->layout || m->inline_rows)) {
                if (npending != -1)
                    ERR(m, l->no, "map '%s' lacks a fallback", out->name);
            } else if (where == IN_TREE) {
                if (out->nnode == 0 || npending > 0 || m->node[m->nnode - 1].op != CLM_N_LEAF)
                    ERR(m, l->no, "tree '%s' is not complete: %d of its tests %s no second branch, so it "
                        "would have no answer there", out->name, npending + (out->nnode == 0),
                        npending + (out->nnode == 0) == 1 ? "has" : "have");
            } else if (where == IN_TABLE) {
                tabledef *t = out->table;

                if (t->nrow == 0)
                    ERR(m, l->no, "table '%s' has no row", t->name);
                table_total(m, t, t->f1, t->rowkey, t->nrow, "row");
                table_total(m, t, t->f2, t->colkey, t->ncol, "column");
            } else if (where == IN_FORM && out->nstep == 0) {
                ERR(m, l->no, "form '%s' has no step", out->name);
            }
            where = TOP;
            continue;
        }
        switch (where) {
        case IN_SKIP:
            continue;
        case IN_POOL:
            if (m->layout) {
                if (!strcmp(pool->name, "law") && !pool->shaped && n == 3 && !strcmp(w[0], "fields"))
                    st_rec(m, l->no, pool, w, n);
                else
                    ERR(m, l->no, "only accent field counts are allowed in layout pools");
            } else if (strcmp(w[0], "rec") == 0)
                st_rec(m, l->no, pool, w, n);
            else
                ERR(m, l->no, "a pool holds 'rec' lines and ends with 'end' (it began on line %d)", opened);
            continue;
        case IN_TREE:
            if (m->layout || m->inline_rows)
                map_row(m, l->no, out, w, n, &npending);
            else
                st_node(m, l->no, out, w, n, &pending, &npending, &cappending, &broken);
            continue;
        case IN_TABLE:
            st_table_line(m, l->no, out->table, w, n);
            continue;
        case IN_FORM:
            st_step(m, l->no, out, w, n);
            continue;
        default:
            break;
        }
        opened = l->no;
        if (strcmp(w[0], "vocab") == 0) {
            st_vocab(m, l->no, w, n);
        } else if (strcmp(w[0], "special") == 0) {
            st_special(m, l->no, w, n);
        } else if (strcmp(w[0], "uses") == 0) {
            st_uses(m, l->no, w, n);
        } else if (strcmp(w[0], "set") == 0) {
            st_set(m, l->no, w, n);
        } else if (strcmp(w[0], "shape") == 0) {
            st_shape(m, l->no, w, n);
        } else if (strcmp(w[0], "check") == 0 || (m->layout && !strcmp(w[0], "probe"))) {
            st_check(m, l->no, w, n);
        } else if (strcmp(w[0], "pool") == 0) {
            pool = st_pool(m, l->no, w, n);
            where = pool != NULL ? IN_POOL : IN_SKIP;
        } else if (!strcmp(w[0], m->layout ? "map" : "tree") ||
                   (!m->layout && f->test_only && !strcmp(w[0], "rows"))) {
            bool direct = !strcmp(w[0], "rows");
            if (m->nnode && m->inline_rows != direct) {
                ERR(m, l->no, "cannot mix ordered rows with a legacy model");
                where = IN_SKIP;
                continue;
            }
            m->inline_rows = direct;
            out = st_tree(m, l->no, w, n);
            where = out != NULL ? IN_TREE : IN_SKIP;
            npending = 0;
            broken = false;
        } else if (!m->layout && strcmp(w[0], "table") == 0) {
            out = st_table(m, l->no, w, n);
            if (out != NULL)
                out->table = &m->table[out->table_index];
            where = out != NULL ? IN_TABLE : IN_SKIP;
        } else if (strcmp(w[0], "form") == 0) {
            out = st_form(m, l->no, w, n);
            where = out != NULL ? IN_FORM : IN_SKIP;
        } else {
            ERR(m, l->no, "'%s' does not begin a statement of a model (vocab, special, uses, set, shape, "
                "pool, tree, table, form, check)", w[0]);
        }
    }
    if (where != TOP)
        ERR(m, opened, "the block that begins here has no 'end'");
}

/* Verification has one answer per ordinal, with no executable conditions.
   Bind the answer sheet only to the exact layout used to number it. A
   change to the input partition must not silently move the expectations. */
typedef struct answer_sheet {
    clarus_datac_file *file;
    char **word;
    int capacity, next, line;
} answer_sheet;

static int next_values(answer_sheet *a)
{
    while (a->next < a->file->nline) {
        clarus_datac_line *l = a->file->line + a->next++;
        if (clarus_datac_skip(l))
            continue;
        a->line = l->no;
        return clarus_datac_words(l->text, a->word, a->capacity);
    }
    return 0;
}

static bool read_answers(model *m, answer_sheet *a)
{
    char **w = a->word;
    if (next_values(a) != 2 || strcmp(w[0], "layout") || strcmp(w[1], m->f->sha256)) {
        clarus_datac_error(m->dc, a->file, a->line, "expected results belong to a different layout");
        return false;
    }
    for (int i = 0; i < m->npool; i++) {
        pooldef *p = m->pool + i;
        if (next_values(a) != 2 || strcmp(w[0], "pool") || strcmp(w[1], p->name))
            return false;
        /* Accent field groups are part of the layout. Their contents
           live only in this test file and the editable accent rules. */
        pooldef records = { .name = p->name, .shaped = p->shaped, .voc = p->voc, .line = p->line };
        int n;
        while ((n = next_values(a)) > 1 && !strcmp(w[0], "rec")) {
            int before = records.nrec;
            st_rec(m, a->line, &records, w, n);
            if (records.nrec == before)
                return false;
        }
        if (n != 1 || strcmp(w[0], "end") || (p->nrec && p->nrec != records.nrec))
            return false;
        for (int j = 0; j < p->nrec; j++)
            if (!records.rec[j].n || strcmp(p->rec[j].name, records.rec[j].name) ||
                p->rec[j].val[0] != records.rec[j].val[0])
                return false;
        *p = records;
    }
    for (int i = 0; i < m->nout; i++) {
        outdef *o = m->out + i;
        if (o->what != OUT_TREE)
            continue;
        if (next_values(a) != 2 || strcmp(w[0], "answers") || strcmp(w[1], o->name))
            return false;
        int n, at = o->first, count = 0;
        int32_t *values = clarus_datac_alloc(m->dc, (size_t)o->nleaf * sizeof *values);
        while ((n = next_values(a)) > 1) {
            long long first;
            if (!clarus_datac_int(w[0], count, count, &first) || n - 1 > o->nleaf - count)
                return false;
            for (int k = 1; k < n; k++) {
                while (m->node[at].op != CLM_N_LEAF)
                    at++;
                clm_node *result = m->node + at++;
                if (o->pool) {
                    int r = nmap_get(&o->pool->by_name, w[k]);
                    if (r < 0 || (!strcmp(o->pool->name, "law") && result->arg != r))
                        return false;
                    o->pool->rec[r].tree = i;
                    result->arg = r;
                } else if (!int32_of(w[k], &result->arg) || (o->unit == CLM_U_MS && result->arg < 0)) {
                    return false;
                }
                values[count++] = result->arg;
            }
        }
        if (n != 1 || strcmp(w[0], "end") || count != o->nleaf)
            return false;
        for (int k = 0; k < m->ncheck; k++) {
            checkdef *c = m->check + k;
            if (c->out != i)
                continue;
            if (c->entry >= (uint32_t)count)
                return false;
            c->want = values[c->entry];
        }
    }
    return !next_values(a);
}

static bool load_answers(model *m, clarus_datac_file *file)
{
    size_t longest = 0;
    for (int j = 0; j < file->nline; j++)
        if (file->line[j].len > longest)
            longest = file->line[j].len;
    answer_sheet a = { .file = file, .capacity = (int)(longest / 2 + 2) };
    a.word = clarus_datac_alloc(m->dc, (size_t)a.capacity * sizeof *a.word);
    if (!read_answers(m, &a)) {
        clarus_datac_error(m->dc, file, a.line, "invalid or incomplete expectations for %s", m->name);
        return false;
    }
    return true;
}

/* ---- what the whole model must satisfy ------------------------------------------------------- */

static long long entries_of(const outdef *o)
{
    if (o->what == OUT_TREE)
        return (long long)o->nleaf + o->nrecord;
    if (o->what == OUT_TABLE)
        return (long long)o->table->nrow * o->table->ncol;
    return o->nstep;
}

static void whole_model(model *m)
{
    clarus_datac *dc = m->dc;
    clarus_datac_file *f = m->f;

    /* Totality: a model that tests sounds was fitted knowing every sound there is. */
    for (int i = 0; i < m->nvoc; i++) {
        const vocab *v = &m->voc[i];
        int count = v->domain == CLARUS_FD_SOUND ? dc->nsound : v->domain == CLARUS_FD_PHONEME ? dc->nphoneme : 0;

        for (int id = 0; id < count; id++) {
            bool found = false;

            for (int k = 0; k < v->nsym; k++)
                found = found || (!v->special[k] && v->sym[k].value == id);
            if (!found) {
                const char *name = v->domain == CLARUS_FD_SOUND ? dc->sound[id].name : dc->phoneme[id].sym;

                ERR(m, v->line, "vocabulary '%s' has no place for %s '%.6s' of the inventory: the model "
                    "must answer for every one, and it was fitted without this one", v->name,
                    dc_domain_name(v->domain), name);
            }
        }
    }
    /* Nothing is declared and left unused: a feature that is listed is bound and hashed, and a
       record that no leaf names would be counted in no output's entries. */
    for (int i = 0; i < m->nfeat; i++)
        if (!m->feat[i].read)
            ERR(m, m->feat[i].line, "feature '%s' is listed and nothing reads it", m->feat[i].name);
    for (int i = 0; i < m->nset; i++)
        if (m->set[i].index < 0)
            ERR(m, m->set[i].line, "set '%s' is declared and no tree tests it", m->set[i].name);
    for (int i = 0; i < m->nshape; i++)
        if ((!m->layout || f->expected) && !m->shape[i].used)
            ERR(m, m->shape[i].line, "shape '%s' is declared and no record has it", m->shape[i].name);
    for (int i = 0; i < m->npool; i++)
        for (int k = 0; k < m->pool[i].nrec; k++)
            if (m->pool[i].rec[k].tree < 0)
                ERR(m, m->pool[i].rec[k].line, "record '%s' is declared and no leaf names it",
                    m->pool[i].rec[k].name);

    /* A measured model says how much of a model each output is, and is held to it. */
    for (int i = 0; i < f->noutput; i++) {
        const clarus_datac_output *d = &f->output[i];
        int at = d->name != NULL ? nmap_get(&m->out_by_name, d->name) : -1;
        outdef *o;
        bool fits;

        if (at < 0) {
            ERR(m, d->line, "the header describes an output '%s' and the model has none of that name",
                d->name != NULL ? d->name : "");
            continue;
        }
        o = &m->out[at];
        if (o->described)
            ERR(m, d->line, "output '%s' is described twice", d->name);
        o->described = true;
        if (d->klass == NULL)
            continue;
        fits = strcmp(d->klass, "constant") == 0 ? o->what == OUT_TREE && o->nleaf == 1
             : strcmp(d->klass, "tree") == 0 ? o->what == OUT_TREE
             : strcmp(d->klass, "table") == 0 ? o->what == OUT_TABLE : o->what == OUT_FORM;
        if (!fits)
            ERR(m, d->line, "the header says output '%s' is of class %s, and the model defines it as a %s",
                d->name, d->klass, o->what == OUT_TREE ? (o->nleaf == 1 ? "tree of one leaf" : "tree")
                                 : o->what == OUT_TABLE ? "table" : "form");
        if (d->entries != entries_of(o))
            ERR(m, d->line, "the header says output '%s' spends %lld entries, and the model spends %lld",
                d->name, d->entries, entries_of(o));
        /* Quarter rule: a tree that spends more than 1/4 entry per context is a table of readings,
           except for a minimal 2-leaf decision tree over >= 3 contexts (which cannot satisfy 1/4
           at small context counts), or trees marked with ground=supportN (N >= 25). */
        if (strcmp(d->klass, "tree") == 0 && o->what == OUT_TREE && d->entries > d->contexts / 4 &&
            !(o->nleaf == 2 && d->contexts >= 3) && d->support < SUPPORT_LEAST)
            ERR(m, d->line, "output %s: %lld entries for %lld distinct contexts is more than a quarter: "
                "that is a list of readings, not a model",
                d->name, d->entries, d->contexts);
    }
    if (!m->layout && f->origin == CLARUS_DO_MEASURED)
        for (int i = 0; i < m->nout; i++)
            if (!m->out[i].described)
                ERR(m, m->out[i].line, "output '%s' of a measured model has no '#: output' line: the "
                    "header says of every output how many observations and contexts it was fitted on and "
                    "how many entries it spends", m->out[i].name);
}

/* ---- writing the compiled model -------------------------------------------------------------- */

typedef struct blob {
    uint8_t *tab[CLM_T_N];
    uint32_t n[CLM_T_N], cap[CLM_T_N];
} blob;

/* Room for `count` more elements of table t (format 3); answers the first of them. */
static void *blob_add(blob *b, int t, uint32_t count)
{
    size_t elem = clm_elem_size(CLARUS_CLM_FORMAT, t);
    void *at;

    if (b->tab[t] == NULL || b->n[t] + count > b->cap[t]) {
        b->cap[t] = (b->n[t] + count) * 2 + 64;
        b->tab[t] = dc_grow(b->tab[t], (size_t)b->cap[t] * elem);
    }
    at = b->tab[t] + (size_t)b->n[t] * elem;
    memset(at, 0, (size_t)count * elem);
    b->n[t] += count;
    return at;
}

static uint32_t uleb_len(uint32_t v)
{
    uint32_t n = 1;

    while (v >= 0x80u) {
        v >>= 7;
        n++;
    }
    return n;
}

static uint32_t put_uleb(uint8_t *buf, uint32_t v)
{
    uint32_t n = 0;

    do {
        uint8_t byte = (uint8_t)(v & 0x7Fu);

        v >>= 7;
        if (v != 0)
            byte |= 0x80u;
        buf[n++] = byte;
    } while (v != 0);
    return n;
}

static clm_select stream_header(const dc_select *s)
{
    clm_select p = { (uint8_t)s->header.terms, (uint8_t)s->header.total, 0, s->header.traces };
    if (s->header.total > UINT8_MAX || s->header.rules > UINT8_MAX)
        return p;
    p.rules = (uint8_t)s->header.rules;
    if (p.total <= CLM_STREAM)
        p.terms = p.terms == CLM_STREAM ? 0 : (uint8_t)(p.terms | CLM_STREAM);
    return p;
}

/* Emit from the end so each forward skip is known before encoding it.
   Consecutive rows with a shared prefix form one conditional block.
   The last row in that block fixes its end, the first writes its test.
   All offsets here are distances from the end of the program. */
static uint32_t write_blocks(uint8_t *end, const outdef *o, unsigned start, unsigned stop_row)
{
    const dc_select *s = o->select;
    uint32_t stop[CLM_STREAM], size = 0;
    const dc_clause *next = NULL;
    for (unsigned i = stop_row; i > start; i--) {
        const dc_clause *row = s->rules + i - 1;
        unsigned shared = i > start + 1 ? dc_shared_tests(row - 1, row) : 0;
        for (unsigned j = dc_shared_tests(row, next); j < row->n; j++)
            stop[j] = size;
        uint32_t result = (s->placement || s->timed) ? 2u * (uint32_t)o->pool->rec[row->result].index :
                          s->result == DC_HEIGHT ? 2u * clm_zz_encode((int32_t)row->result) :
                          (s->band || s->result == DC_DURATION) ? 2u * row->result : row->result;
        size += uleb_len(result);
        if (end)
            put_uleb(end - size, result);
        for (unsigned j = row->n; j > shared; j--) {
            unsigned op = row->ops[j - 1];
            unsigned id = 2 * (op & DC_TEST_ID) + !!(op & DC_NEGATE);
            unsigned test = dc_tagged(s) ? 2 * id + 1 : CLM_MAX_COUNT + 1 + id;
            uint32_t span = size - stop[j - 1];
            size += uleb_len(span);
            if (end)
                put_uleb(end - size, span);
            size += uleb_len(test);
            if (end)
                put_uleb(end - size, test);
        }
        next = row;
    }
    return size;
}

/* Each diagnostic clause retains all but the last condition of its
   predecessor. Append the new conditions, then count how many clauses
   finish without appending another condition. The last, empty clause
   is implicit. This stream has no return values or jump offsets. */
static uint32_t write_trace(uint8_t *dst, const dc_select *s)
{
    uint32_t size = 0;
    unsigned prefix = 0;
    for (int i = 0; i < s->nentry - 1;) {
        const dc_clause *row = s->traces + i;
        unsigned run = 1;
        while (i + (int)run < s->nentry - 1 && s->traces[i + run].n + run == row->n)
            run++;
        for (unsigned j = prefix; j < row->n; j++) {
            unsigned drop = j + 1 == row->n ? run : 0;
            uint32_t op = 4u * row->ops[j] + (drop < 3 ? drop : 3);
            size += dst ? put_uleb(dst + size, op) : uleb_len(op);
            if (drop >= 3) {
                if (dst)
                    dst[size] = (uint8_t)(drop - 3);
                size++;
            }
        }
        prefix = row->n - run;
        i += (int)run;
    }
    return size;
}

/* Size and emit the same clause stream. The final unconditional
   synthesis clause naturally clears the prefix before diagnostics. */
static uint32_t write_clauses(uint8_t *dst, const outdef *o)
{
    const dc_select *s = o->select;
    const dc_clause *last = NULL;
    clm_select header = stream_header(s);
    bool wide = clm_wide(&header);
    uint32_t size = 0;
    unsigned rules = s->header.rules;
    unsigned first = 0;
    if (s->result == DC_COUNT || dc_tagged(s)) {
        if (s->band) {
            const dc_band *band = s->band;
            unsigned n = band->columns * (unsigned)band->levels;
            unsigned base = band->columns == CLM_BAND_SPANS ? 1 : 2;
            size = 4u * (n + base);
            if (dst) {
                uint32_t *table = (uint32_t *)(void *)dst;
                table[0] = band->split;
                if (base == 1)
                    table[0] |= (uint32_t)band->levels << 16;
                else
                    table[1] = band->levels | ((uint32_t)band->columns << 16);
                for (unsigned j = 0; j < n; j++)
                    table[j + base] = (uint32_t)o->pool->rec[band->records[j]].index;
            }
        }
        for (unsigned start = 0; start < rules;) {
            unsigned stop = !start && s->band ? s->band->split : rules;
            uint32_t bytes = write_blocks(NULL, o, start, stop);
            if (dst)
                put_uleb(dst + size, bytes);
            size += uleb_len(bytes) + bytes;
            if (dst)
                write_blocks(dst + size, o, start, stop);
            start = stop;
        }
        if (dc_tagged(s))
            return size + write_trace(dst ? dst + size : NULL, s);
        first = rules;
    }
    for (unsigned i = first; i < rules + (unsigned)s->nentry; i++) {
        const dc_clause *row = i < rules ? s->rules + i : s->traces + (i - rules);
        unsigned prefix = dc_common_ops(last, row);
        if (prefix > 15)
            prefix = 15;
        if (row->n - prefix > 7)
            prefix = 0;
        unsigned n = row->n - prefix;
        unsigned signs = wide && i < rules ? (n + 7u) / 8u : 0;
        if (dst) {
            dst[size] = (uint8_t)(prefix ? CLM_STREAM | (n << 4) | prefix : n);
            uint8_t *bits = dst + size + 1;
            memset(bits, 0, signs);
            for (unsigned j = 0; j < n; j++) {
                unsigned op = row->ops[prefix + j];
                if (!header.rules) {
                    bits[2 * j] = (uint8_t)op;
                    bits[2 * j + 1] = (uint8_t)(op >> 8);
                    continue;
                }
                uint8_t id = (uint8_t)(op & DC_TEST_ID);
                if (op & DC_NEGATE) {
                    if (wide)
                        bits[j / 8] |= (uint8_t)(1u << (j & 7));
                    else
                        id |= CLM_STREAM;
                }
                bits[signs + j] = id;
            }
        }
        size += 1 + signs + (header.rules ? n : 2 * n);
        if (i < rules) {
            uint32_t index = s->result != DC_RECORD ? row->result : (uint32_t)o->pool->rec[row->result].index;
            size += dst ? put_uleb(dst + size, index) : uleb_len(index);
        }
        last = row;
    }
    return size;
}

static void blob_uleb(blob *b, int t, uint32_t v)
{
    uint8_t buf[5];
    uint32_t n = put_uleb(buf, v);
    memcpy(blob_add(b, t, n), buf, n);
}

unsigned dc_row_result(uint8_t buf[5], int32_t v)
{
    uint32_t n;

    if (v >= 0 && v < 48) {
        buf[0] = (uint8_t)v;
        n = 1;
    } else if (v >= 48 && v < 48 + (0x7D - 0x30) * 256) {
        uint32_t u = (uint32_t)(v - 48);

        buf[0] = (uint8_t)(0x30u + (u >> 8));
        buf[1] = (uint8_t)(u & 0xFFu);
        n = 2;
    } else if (v >= -32768 && v < 0) {
        uint16_t u = (uint16_t)(int16_t)v;

        buf[0] = 0x7Du;
        buf[1] = (uint8_t)(u & 0xFFu);
        buf[2] = (uint8_t)(u >> 8);
        n = 3;
    } else if (v >= 0 && v <= 65535) {
        uint16_t u = (uint16_t)v;

        buf[0] = 0x7Eu;
        buf[1] = (uint8_t)(u & 0xFFu);
        buf[2] = (uint8_t)(u >> 8);
        n = 3;
    } else {
        uint32_t u = (uint32_t)v;

        buf[0] = 0x7Fu;
        buf[1] = (uint8_t)(u & 0xFFu);
        buf[2] = (uint8_t)((u >> 8) & 0xFFu);
        buf[3] = (uint8_t)((u >> 16) & 0xFFu);
        buf[4] = (uint8_t)(u >> 24);
        n = 5;
    }
    return n;
}

static void row_result(blob *b, int32_t v)
{
    uint8_t buf[5];
    unsigned n = dc_row_result(buf, v);
    memcpy(blob_add(b, CLM_T_NODE, n), buf, n);
}

static uint32_t blob_str(blob *b, const char *s)
{
    uint32_t at = b->n[CLM_T_STR];

    memcpy(blob_add(b, CLM_T_STR, (uint32_t)strlen(s) + 1), s, strlen(s) + 1);
    return at;
}

static uint32_t blob_ints(blob *b, const int32_t *v, int n)
{
    uint32_t at = b->n[CLM_T_INT];

    if (n > 0)
        memcpy(blob_add(b, CLM_T_INT, (uint32_t)n), v, (size_t)n * sizeof *v);
    return at;
}

static int by_value(const void *a, const void *b)
{
    int32_t x = *(const int32_t *)a, y = *(const int32_t *)b;

    return x < y ? -1 : x > y;
}

typedef struct ranked_record {
    record *row;
    uint32_t uses;
    bool live;
} ranked_record;

static int record_order(const void *pa, const void *pb)
{
    const ranked_record *a = pa, *b = pb;
    if (a->uses != b->uses)
        return a->uses > b->uses ? -1 : 1;
    if (a->row->n != b->row->n)
        return a->row->n < b->row->n ? -1 : 1;
    for (int i = 0; i < a->row->n; i++)
        if (a->row->val[i] != b->row->val[i])
            return a->row->val[i] < b->row->val[i] ? -1 : 1;
    return 0;
}

/* A reference and a layout can introduce the same records in different
   orders. Assign short operands to the most frequent returns. A band's
   record indices are fixed-width cells, so they don't vote on this order.
   Keep the original order in pools still serving a reference output. */
static ranked_record *rank_records(model *m, pooldef *p)
{
    if (p->nrec < 2)
        return NULL;
    for (int i = 0; i < m->nout; i++)
        if (m->out[i].pool == p && !m->out[i].select)
            return NULL;
    ranked_record *order = clarus_datac_alloc(m->dc, (size_t)p->nrec * sizeof *order);
    for (int i = 0; i < p->nrec; i++)
        order[i].row = &p->rec[i];
    for (int i = 0; i < m->nout; i++) {
        const dc_select *s = m->out[i].select;
        if (m->out[i].pool != p)
            continue;
        /* A frequency by span table can describe combinations that no
           context selects. Only a separate program needs the whole grid. */
        if (s->fused) {
            for (int j = 0; j < s->nentry; j++)
                order[s->traces[j].result].live = true;
        } else if (s->band) {
            unsigned count = s->band->columns * (unsigned)s->band->levels;
            for (unsigned j = 0; j < count; j++)
                order[s->band->records[j]].live = true;
        }
        if (!s->band) {
            for (unsigned j = 0; j < s->header.rules; j++) {
                ranked_record *r = order + s->rules[j].result;
                r->uses++;
                if (!s->fused)
                    r->live = true;
            }
        }
    }
    qsort(order, (size_t)p->nrec, sizeof *order, record_order);
    return order;
}

/* The rows of the pools that a leaf names, each stored once however many pools hold it. */
static void write_records(model *m, blob *b)
{
    int total = 0, cap = 64;
    record **slot;
    int nrow = 0;

    for (int i = 0; i < m->npool; i++)
        total += m->pool[i].nrec;
    while (cap < total * 2)
        cap *= 2;
    slot = clarus_datac_alloc(m->dc, (size_t)cap * sizeof *slot);
    *(uint32_t *)blob_add(b, CLM_T_RECOFF, 1) = 0;
    for (int i = 0; i < m->npool; i++) {
        pooldef *p = &m->pool[i];
        /* Within a pool a row is written once: a second record with the same row is refused. */
        record **mine = clarus_datac_alloc(m->dc, (size_t)cap * sizeof *mine);
        ranked_record *order = rank_records(m, p);

        for (int k = 0; k < p->nrec; k++) {
            record *r = order ? order[k].row : &p->rec[k];
            uint32_t h = clarus_pack_hash(r->val, (size_t)r->n * sizeof *r->val, CLARUS_FNV_SEED + (uint32_t)r->n);
            uint32_t at;

            for (at = h & (uint32_t)(cap - 1); mine[at] != NULL; at = (at + 1) & (uint32_t)(cap - 1))
                if (mine[at]->n == r->n && memcmp(mine[at]->val, r->val, (size_t)r->n * sizeof *r->val) == 0)
                    break;
            /* Distinct named targets can compile to the same program
               after an edit. Intern it without changing their outputs. */
            if (mine[at] != NULL && r->tree >= 0 && m->out[r->tree].accent) {
                r->index = mine[at]->index;
                continue;
            }
            if (mine[at] != NULL) {
                ERR(m, r->line, "record '%s' repeats record '%s' of line %d: a pooled row is stored once",
                    r->name, mine[at]->name, mine[at]->line);
                continue;
            }
            mine[at] = r;
            if (r->tree < 0 || (order && !order[k].live))
                continue;
            for (at = h & (uint32_t)(cap - 1); slot[at] != NULL; at = (at + 1) & (uint32_t)(cap - 1))
                if (slot[at]->n == r->n && memcmp(slot[at]->val, r->val, (size_t)r->n * sizeof *r->val) == 0)
                    break;
            if (slot[at] != NULL) {
                r->index = slot[at]->index;
                continue;
            }
            slot[at] = r;
            r->index = nrow++;
            if (r->n > 0)
                memcpy(blob_add(b, CLM_T_RECVAL, (uint32_t)r->n), r->val, (size_t)r->n * sizeof *r->val);
            *(uint32_t *)blob_add(b, CLM_T_RECOFF, 1) = b->n[CLM_T_RECVAL];
        }
    }
}

typedef struct set_sort_ent {
    uint32_t        uid;
    uint32_t        freq, first;
    uint16_t        nbits;
    uint16_t        nloose;
    uint32_t        words;
    const uint32_t *wptr;
} set_sort_ent;

static int cmp_set_payload(const set_sort_ent *a, const set_sort_ent *b)
{
    if (a->nbits != b->nbits)
        return a->nbits < b->nbits ? -1 : 1;
    if (a->nloose != b->nloose)
        return a->nloose < b->nloose ? -1 : 1;
    if (a->words > 0) {
        int c = memcmp(a->wptr, b->wptr, (size_t)a->words * sizeof *a->wptr);

        if (c != 0)
            return c;
    }
    return a->uid < b->uid ? -1 : a->uid > b->uid ? 1 : 0;
}

static int cmp_set_by_freq(const void *pa, const void *pb)
{
    const set_sort_ent *a = pa, *b = pb;

    if (a->freq != b->freq)
        return a->freq > b->freq ? -1 : 1;
    return cmp_set_payload(a, b);
}

static int cmp_set_by_first(const void *pa, const void *pb)
{
    const set_sort_ent *a = pa, *b = pb;
    if (a->first != b->first)
        return a->first < b->first ? -1 : 1;
    return cmp_set_payload(a, b);
}

static int cmp_set_by_bits(const void *pa, const void *pb)
{
    return cmp_set_payload(pa, pb);
}

static void write_tests(model *m, const outdef *o, clm_guard *t, const dc_predicate *tests,
                        unsigned count, const uint32_t *set_remap)
{
    for (unsigned j = 0; j < count; j++) {
        const dc_predicate *pred = tests + j;
        if (pred->op == CLM_N_IN && set_remap[pred->arg] > UINT16_MAX)
            ERR(m, o->line, "set index exceeds the guard instruction range");
        t[j].feat = (uint8_t)pred->pos;
        t[j].op = pred->op == CLM_N_LT && pred->arg > INT16_MAX ? CLM_G_HIGH_LT : (uint8_t)pred->op;
        t[j].arg = pred->op == CLM_N_IN ? (uint16_t)set_remap[pred->arg] : (uint16_t)pred->arg;
    }
}

/* Join an ordered diagnostic clause to its proven answer. An edit
   can split one diagnostic entry across answers. Keep both programs in that
   case, or when the next clause cannot reuse the required prefix. */
static void fuse_rules(dc_select *s)
{
    if (!s || s->nentry < 2)
        return;
    int first = -1;
    for (int i = 0; i < s->nentry; i++) {
        const dc_clause *row = s->traces + i;
        if (row->binding == DC_MIXED || (!row->n != (i == s->nentry - 1)) ||
            (i && dc_common_ops(row - 1, row) + 1u < (row - 1)->n))
            return;
        if (first < 0 && row->binding == DC_UNIFORM)
            first = i;
    }
    if (first < 0)
        return;
    /* Unreachable clauses keep their ordinal and a valid operand. */
    uint32_t result = s->traces[first].result;
    for (int i = 0; i < s->nentry; i++) {
        dc_clause *row = s->traces + i;
        if (row->binding == DC_UNIFORM)
            result = row->result;
        else
            row->result = result;
    }
    s->fused = true;
}

static void row_test(blob *b, unsigned op, unsigned pos, int32_t arg, const uint32_t *set_remap)
{
    uint8_t tag = (uint8_t)(128u | ((op - 1) << 5) | (pos < 31 ? pos : 31));
    *(uint8_t *)blob_add(b, CLM_T_NODE, 1) = tag;
    if (pos >= 31)
        *(uint8_t *)blob_add(b, CLM_T_NODE, 1) = (uint8_t)pos;
    blob_uleb(b, CLM_T_NODE, op == CLM_N_IN ? set_remap[arg] : clm_zz_encode(arg));
}

static bool unbound(const outdef *o)
{
    return o->what == OUT_TREE && !o->accent && !o->setting && !o->select;
}

static void write_rows(blob *b, const model *m, const outdef *o, const uint32_t *set_remap)
{
    const dc_select *s = o->select;
    if (!s) {
        /* Literal test rows, expected answers and legacy imports all use
           the same guard/result stream. No branch targets are needed. */
        for (int i = 0; i < o->nnode; i++) {
            const clm_node *t = m->node + o->first + i;
            if (t->op == CLM_N_LEAF)
                row_result(b, o->pool ? o->pool->rec[t->arg].index : t->arg);
            else
                row_test(b, t->op, t->feat, t->arg, set_remap);
        }
        return;
    }
    unsigned prefix = 0;
    for (int i = 0; i < s->nentry; i++) {
        const dc_clause *row = s->traces + i;
        for (unsigned j = prefix; j < row->n; j++) {
            const dc_predicate *t = s->tests + row->ops[j];
            row_test(b, (unsigned)t->op, (unsigned)t->pos, t->arg, set_remap);
        }
        int32_t value = s->result == DC_RECORD ? o->pool->rec[row->result].index : (int32_t)row->result;
        row_result(b, value);
        prefix = row->n ? row->n - 1u : 0;
    }
}

/* During proof both the spelling of a condition in the source and the
   diagnostic map can introduce sets. Only retain masks actually read by
   the chosen program, including any separate diagnostic clauses. */
static uint32_t *program_sets(const model *m, uint32_t *first)
{
    uint32_t pos = 0;
    uint32_t *uses = clarus_datac_alloc(m->dc, (size_t)m->nsetused * sizeof *uses);
    for (int i = 0; i < m->nout; i++) {
        const outdef *o = m->out + i;
        const dc_select *s = o->select;
        const dc_guard *g = o->setting ? o->setting->guard : NULL;
        if (unbound(o)) {
            for (int j = 0; j < o->nnode; j++) {
                const clm_node *t = m->node + o->first + j;
                if (t->op == CLM_N_IN)
                    uses[t->arg]++;
            }
        } else if (s && s->fused) {
            unsigned prefix = 0;
            for (int k = 0; k < s->nentry; k++) {
                const dc_clause *row = s->traces + k;
                for (unsigned j = prefix; j < row->n; j++) {
                    const dc_predicate *t = s->tests + row->ops[j];
                    if (t->op == CLM_N_IN) {
                        if (!first[t->arg])
                            first[t->arg] = ++pos;
                        uses[t->arg]++;
                    }
                }
                prefix = row->n ? row->n - 1u : 0;
            }
        } else if (s || g) {
            const dc_predicate *tests = s ? s->tests : g->tests;
            unsigned count = s ? s->header.total : g->result.total;
            for (unsigned j = 0; j < count; j++)
                if (tests[j].op == CLM_N_IN)
                    uses[tests[j].arg]++;
        }
    }
    return uses;
}

/* An unused opcode byte can stand for a whole comparison.
   Score candidates by bytes removed. Only short arguments participate:
   the bundle codec reserves set 127 for the next new mask, so a hidden
   reference must never change the order in which those masks appear. */
enum { SHORT_KEYS = 3 * 256 * 128 };

static unsigned short_key(unsigned op, unsigned feat, int32_t arg)
{
    uint32_t v = op == CLM_N_IN ? (uint32_t)arg : clm_zz_encode(arg);
    if (op < CLM_N_IN || op > CLM_N_EQ || v >= CLM_HOT_SETS)
        return SHORT_KEYS;
    return ((op - CLM_N_IN) * 256u + feat) * 128u + v;
}

/* Keep the highest scores, breaking ties by key. Assign the selected
   tags in key order so related tests have nearby codes. */
static unsigned most_frequent(const uint32_t *score, unsigned n, int32_t *winners, unsigned limit)
{
    unsigned count = 0;
    for (unsigned key = 0; key < n; key++) {
        if (!score[key])
            continue;
        unsigned j = count;
        if (j == limit) {
            if (score[key] <= score[winners[j - 1]])
                continue;
            j--;
        } else {
            count++;
        }
        while (j && score[key] > score[winners[j - 1]]) {
            winners[j] = winners[j - 1];
            j--;
        }
        winners[j] = (int32_t)key;
    }
    qsort(winners, count, sizeof *winners, by_value);
    return count;
}

/* The second pass reads format 9, including its initial dictionary. */
static bool read_comparison(const uint8_t *code, uint32_t size, uint32_t *pos, const clm_guard *prior,
                            uint8_t *op, uint16_t *feat, int32_t *arg)
{
    if (!clm_row_token(prior ? CLARUS_CLM_FORMAT_ANSWERS : CLARUS_CLM_FORMAT_ROWS,
                       code, size, pos, op, feat, arg))
        return false;
    if (*op == CLM_N_SHORT) {
        if (!prior)
            return false;
        const clm_guard *g = prior + *feat;
        *feat = g->feat;
        *op = g->op;
        *arg = (int16_t)g->arg;
    }
    return true;
}

/* Give related comparisons nearby opcodes. Keep the original key
   order for ties when choosing the most frequent comparisons. */
static int by_feature(const void *a, const void *b)
{
    int32_t x = *(const int32_t *)a, y = *(const int32_t *)b;
    int fx = (x / 128) % 256, fy = (y / 128) % 256;

    return fx != fy ? fx - fy : x - y;
}

/* Pick whole comparisons first. Then give each operator's most
   frequent remaining features their own tags. Re-score comparisons
   once using the cost of a literal feature in the new assignment. */
static bool shorten_rows(model *m, blob *b, uint32_t *offsets, clm_guard *table, uint8_t *map)
{
    uint8_t *code = b->tab[CLM_T_NODE];
    uint32_t size = b->n[CLM_T_NODE];
    unsigned count = map ? CLM_DENSE_COUNT : CLM_SHORT_COUNT;
    unsigned cost = map ? CLM_MAP_BYTES + (count - CLM_SHORT_COUNT) * sizeof *table : count * sizeof *table;
    if (size <= cost)
        return false;

    uint32_t *freq = clarus_datac_alloc(m->dc, SHORT_KEYS * sizeof *freq);
    uint32_t features[3 * 256] = {0};
    const clm_guard *prior = map ? table : NULL;
    uint8_t op;
    uint16_t feat;
    int32_t arg;
    for (uint32_t pos = 0; pos < size;) {
        if (!read_comparison(code, size, &pos, prior, &op, &feat, &arg))
            return false;
        if (op != CLM_N_LEAF) {
            unsigned key = short_key(op, feat, arg);
            if (key < SHORT_KEYS)
                freq[key]++;
            features[(op - CLM_N_IN) * 256u + feat]++;
        }
    }

    int32_t winners[CLM_DENSE_COUNT];
    uint8_t slots[3 * 256];
    if (map) {
        if (most_frequent(freq, SHORT_KEYS, winners, count) < count)
            return false;
        for (unsigned i = 0; i < count; i++)
            features[winners[i] / 128] -= freq[winners[i]];
        memset(slots, CLM_FEATURE_TAGS - 1, sizeof slots);
        memset(map, 0, CLM_MAP_BYTES);
        for (unsigned k = 0; k < 3; k++) {
            int32_t ids[CLM_FEATURE_TAGS - 1];
            unsigned used = most_frequent(features + k * 256u, 256, ids, CLM_FEATURE_TAGS - 1);
            for (unsigned j = 0; j < used; j++) {
                map[k * CLM_FEATURE_TAGS + j] = (uint8_t)ids[j];
                slots[k * 256u + ids[j]] = (uint8_t)j;
            }
        }
    }
    for (unsigned key = 0; key < SHORT_KEYS; key++) {
        unsigned id = key / 128u;
        if (map ? slots[id] == CLM_FEATURE_TAGS - 1 : id % 256u >= 31u)
            freq[key] *= 2u;
    }
    if (most_frequent(freq, SHORT_KEYS, winners, count) < count)
        return false;
    if (map)
        qsort(winners, count, sizeof *winners, by_feature);
    memset(freq, 0, SHORT_KEYS * sizeof *freq);
    for (unsigned i = 0; i < count; i++)
        freq[winners[i]] = 256u - count + i;

    /* Some individual instructions can grow. Commit the new offsets
       and dictionary only if the whole program gets smaller. */
    uint8_t *out = clarus_datac_alloc(m->dc, size);
    uint32_t *starts = clarus_datac_alloc(m->dc, (size_t)m->nout * sizeof *starts);
    uint32_t at = 0, pos = 0;
    for (int i = 0; i < m->nout; i++) {
        const outdef *o = m->out + i;
        if (!unbound(o) && !(o->select && o->select->fused))
            continue;
        starts[i] = at;
        for (uint32_t j = 0; j < 2u * (uint32_t)o->nleaf - 1u; j++) {
            uint32_t start = pos;
            if (!read_comparison(code, size, &pos, prior, &op, &feat, &arg))
                return false;
            unsigned key = op == CLM_N_LEAF ? SHORT_KEYS : short_key(op, feat, arg);
            if (at == size)
                return false;
            if (key < SHORT_KEYS && freq[key]) {
                out[at++] = (uint8_t)freq[key];
            } else if (map && op != CLM_N_LEAF) {
                unsigned k = op - CLM_N_IN;
                unsigned slot = slots[k * 256u + feat];
                uint32_t v = op == CLM_N_IN ? (uint32_t)arg : clm_zz_encode(arg);
                if (1u + (slot == CLM_FEATURE_TAGS - 1) + uleb_len(v) > size - at)
                    return false;
                out[at++] = (uint8_t)(128u + k * CLM_FEATURE_TAGS + slot);
                if (slot == CLM_FEATURE_TAGS - 1)
                    out[at++] = (uint8_t)feat;
                at += put_uleb(out + at, v);
            } else {
                if (pos - start > size - at)
                    return false;
                memcpy(out + at, code + start, pos - start);
                at += pos - start;
            }
        }
    }
    if (pos != size || size - at <= cost)
        return false;
    uint32_t old_end = size, new_end = at;
    for (int i = m->nout; i-- > 0;) {
        const outdef *o = m->out + i;
        if (!unbound(o) && !(o->select && o->select->fused))
            continue;
        if (o->select)
            o->select->program_bytes = o->select->program_bytes - (old_end - offsets[i]) + (new_end - starts[i]);
        old_end = offsets[i];
        new_end = offsets[i] = starts[i];
    }
    for (unsigned i = 0; i < count; i++) {
        unsigned key = winners[i], v = key % 128u;
        table[i].feat = (uint8_t)(key / 128u);
        table[i].op = (uint8_t)(CLM_N_IN + key / (256u * 128u));
        table[i].arg = table[i].op == CLM_N_IN ? (uint16_t)v : (uint16_t)clm_zz_decode(v);
    }
    memcpy(code, out, at);
    b->n[CLM_T_NODE] = at;
    return true;
}

/* Keep the set numbering and the short codes fixed. Use the existing
   eight bytes of each descriptor for the mask itself if every member
   has a direct bit. Otherwise keep the general representation intact. */
static bool pack_masks(clarus_datac *dc, blob *b)
{
    uint32_t count = b->n[CLM_T_SET];
    if (!count || !b->n[CLM_T_BITS])
        return false;
    const clm_set_v2 *sets = (const clm_set_v2 *)(const void *)b->tab[CLM_T_SET];
    const uint32_t *bits = (const uint32_t *)(const void *)b->tab[CLM_T_BITS];
    uint32_t *masks = clarus_datac_alloc(dc, (size_t)count * sizeof *sets);
    for (uint32_t i = 0; i < count; i++) {
        const clm_set_v2 *s = sets + i;
        if (s->nbits > CLM_MASK_LIMIT)
            return false;
        uint32_t *mask = masks + i * 2u;
        unsigned words = (s->nbits + 31u) / 32u;
        const uint32_t *p = bits + s->bits;
        memcpy(mask, p, words * sizeof *mask);
        for (unsigned j = 0; j < s->nloose; j++) {
            unsigned bit = clm_mask_bit((int32_t)p[words + j]);
            if (bit == CLM_MASK_BITS)
                return false;
            mask[bit / 32u] |= UINT32_C(1) << (bit % 32u);
        }
    }
    memcpy(b->tab[CLM_T_SET], masks, (size_t)count * sizeof *sets);
    b->n[CLM_T_BITS] = 0;
    return true;
}

/* The pack compressor learns from the preceding membership bits.
   Group categories that often agree or often exclude each other.
   Squared correlation treats both relationships equally. Count at
   most 65535 observations so the two products below fit in 64 bits. */
static void order_sounds(const uint8_t *data, uint32_t n, unsigned width, uint8_t map[CLM_MASK_BITS])
{
    uint32_t pair[CLM_MASK_BITS][CLM_MASK_BITS] = { { 0 } };
    uint8_t bits[CLM_MASK_BITS], path[CLM_MASK_BITS];
    if (n > UINT16_MAX)
        n = UINT16_MAX;
    for (unsigned j = 0; j < CLM_MASK_BITS; j++)
        if (map[j] != 255)
            bits[map[j]] = (uint8_t)j;
    for (uint32_t i = 0; i < n; i++) {
        const uint8_t *mask = data + 8u * i;
        for (unsigned a = 0; a < width; a++) {
            if (!(mask[bits[a] / 8u] & (1u << (bits[a] & 7u))))
                continue;
            for (unsigned b = 0; b <= a; b++)
                pair[a][b] += (mask[bits[b] / 8u] >> (bits[b] & 7u)) & 1u;
        }
    }
    for (unsigned a = 0; a < width; a++) {
        for (unsigned b = 0; b < a; b++) {
            uint64_t x = pair[a][a], y = pair[b][b];
            uint64_t seen = pair[a][b] * n, expected = x * y;
            uint64_t d = seen > expected ? seen - expected : expected - seen;
            uint64_t var = x * (n - x) * y * (n - y);
            pair[a][b] = pair[b][a] = (uint32_t)(d * d / (1 + (var >> 16)));
        }
    }
    /* Try each starting category. Favour the most recent neighbours. */
    unsigned best = 0;
    for (unsigned start = 0; start < width; start++) {
        bool used[CLM_MASK_BITS] = { false };
        unsigned score = 0;
        path[0] = (uint8_t)start;
        used[start] = true;
        for (unsigned i = 1; i < width; i++) {
            unsigned next = width, gain = 0;
            for (unsigned j = 0; j < width; j++) {
                if (used[j])
                    continue;
                unsigned value = 0;
                for (unsigned k = 1; k <= i && k <= 4; k++)
                    value += pair[path[i - k]][j] * (12u / k);
                if (next == width || value > gain) {
                    next = j;
                    gain = value;
                }
            }
            path[i] = (uint8_t)next;
            used[next] = true;
            score += gain;
        }
        if (score > best) {
            best = score;
            for (unsigned j = 0; j < width; j++)
                map[bits[path[j]]] = (uint8_t)j;
        }
    }
}

/* Keep one bit per category used anywhere in this section. The map
   retains the full category numbering, including negative values and
   the three sentinels. Compare the packed cost with six-byte masks
   including both formats' maps before committing to the conversion. */
static bool sound_masks(blob *b)
{
    uint32_t n = b->n[CLM_T_SET];
    uint8_t *data = b->tab[CLM_T_SET];
    if (n < 256u || n >= CLM_SET_LIMIT)
        return false;
    uint8_t active[8] = { 0 }, map[CLM_MASK_BITS];
    for (uint32_t i = 0; i < n; i++)
        for (unsigned j = 0; j < 8; j++)
            active[j] |= data[i * 8u + j];
    unsigned width = 0;
    for (unsigned j = 0; j < CLM_MASK_BITS; j++)
        map[j] = (uint8_t)(((active[j / 8u] >> (j & 7u)) & 1u) ? width++ : 255u);
    if (!width || width >= CLM_MASK_BITS ||
        (n * width + 7u) / 8u + sizeof map >= n * CLM_SLIM_BYTES + CLM_HIGH_BYTES)
        return false;

    order_sounds(data, n, width, map);
    memcpy(blob_add(b, CLM_T_INT, sizeof map / 4u), map, sizeof map);
    uint32_t pos = 0;
    for (uint32_t i = 0; i < n; i++) {
        uint8_t mask[8];
        memcpy(mask, data + i * 8u, sizeof mask);
        /* Clear the new bytes only. The first can overlap the last
           byte of the preceding mask. */
        size_t first = (pos + 7u) / 8u;
        memset(data + first, 0, (pos + width + 7u) / 8u - first);
        for (unsigned j = 0; j < CLM_MASK_BITS; j++) {
            if (map[j] == 255)
                continue;
            uint32_t bit = pos + map[j];
            data[bit / 8u] |= (uint8_t)(((mask[j / 8u] >> (j & 7u)) & 1u) << (bit & 7u));
        }
        pos += width;
    }
    b->n[CLM_T_SET] = n | (width << CLM_SET_SHIFT);
    return true;
}

/* Use a short time code only if the reader will recover every field,
   including the original numerator and denominator. Reducing a fraction
   would change the diagnostic spelling of a placement. */
static bool encode_time(const clarus_clm_tform *f, uint16_t *code)
{
    unsigned pair = f->a * CLM_TIME_ANCHORS + f->b;
    unsigned pos;

    if (pair >= 512)
        return false;
    if (f->a == f->b) {
        if (f->offset < -64 || f->offset > 63)
            return false;
        pos = (unsigned)(f->offset + 64);
    } else if (f->den == 100) {
        pos = f->num;
    } else {
        unsigned i;
        if (f->offset < -1 || f->offset > 1)
            return false;
        for (i = 0; i < CLM_TIME_RATIOS; i++)
            if (f->num == clm_time_ratio[i][0] && f->den == clm_time_ratio[i][1])
                break;
        if (i == CLM_TIME_RATIOS)
            return false;
        pos = 101u + 3u * i + (unsigned)(f->offset + 1);
    }
    *code = (uint16_t)((pair << 7) | pos);
    clarus_clm_tform check;
    return clm_decode_time(*code, &check) && !memcmp(f, &check, sizeof check);
}

static bool narrow_times(blob *b)
{
    uint32_t n = b->n[CLM_T_TFORM], shapes = b->n[CLM_T_SHAPE];
    const clarus_clm_tform *tf = (const clarus_clm_tform *)(const void *)b->tab[CLM_T_TFORM];
    if (!n || n > UINT16_MAX)
        return false;
    uint16_t *codes = malloc(n * sizeof *codes);
    if (!codes)
        return false;
    for (uint32_t i = 0; i < n; i++) {
        if (!encode_time(&tf[i], &codes[i])) {
            free(codes);
            return false;
        }
    }
    free(b->tab[CLM_T_TFORM]);
    b->tab[CLM_T_TFORM] = (uint8_t *)codes;
    /* Shapes were emitted in order without gaps. Keep exclusive ends
       unless every shape consists of one point, as in the pitch maps. */
    bool single = true;
    for (uint32_t i = 0; i < shapes; i++) {
        uint8_t *data = b->tab[CLM_T_SHAPE];
        clm_shape shape;
        memcpy(&shape, data + i * sizeof shape, sizeof shape);
        uint16_t end = (uint16_t)(shape.first + shape.count);
        memcpy(data + i * sizeof end, &end, sizeof end);
        if (shape.count != 1)
            single = false;
    }
    if (single)
        b->n[CLM_T_SHAPE] = 0;
    return true;
}

/* Preserve both the set order and the low 32 categories. For the upper
   word, keep only the bit positions used anywhere in this section. */
static bool narrow_masks(blob *b)
{
    uint32_t n = b->n[CLM_T_SET], active = 0;
    uint8_t *data = b->tab[CLM_T_SET];
    if (n <= CLM_HIGH_BYTES / 2)
        return false;
    for (uint32_t i = 0; i < n; i++) {
        uint32_t high;
        memcpy(&high, data + (size_t)i * 8u + 4u, 4);
        active |= high;
    }
    uint8_t map[CLM_HIGH_BYTES];
    unsigned next = 32;
    for (unsigned j = 0; j < CLM_HIGH_BYTES; j++)
        map[j] = (uint8_t)((active >> j) & 1u ? next++ : 255u);
    if (next > CLM_SLIM_BYTES * 8)
        return false;
    memcpy(blob_add(b, CLM_T_INT, sizeof map / 4u), map, sizeof map);
    for (uint32_t i = 0; i < n; i++) {
        uint8_t *dst = data + (size_t)i * CLM_SLIM_BYTES;
        const uint8_t *src = data + (size_t)i * 8u;
        uint32_t high;
        uint16_t bits = 0;
        memcpy(&high, src + 4, 4);
        for (unsigned j = 0; j < CLM_HIGH_BYTES; j++)
            if ((high >> j) & 1u)
                bits |= (uint16_t)(1u << (map[j] - 32u));
        memmove(dst, src, 4);
        memcpy(dst + 4, &bits, 2);
    }
    return true;
}

/* Share repeated results within groups of adjacent blocks. The map is
   reconstructed from the original values when unpacking the family.
   Keep literal answers if the table would cost more than it saves. */
static bool pack_answers(model *m, blob *b, uint32_t count, uint32_t *offsets)
{
    clarus_datac *dc = m->dc;
    uint32_t size = b->n[CLM_T_NODE], pos = 0, at = 0, ordinal = 0;
    const uint8_t *code = b->tab[CLM_T_NODE];
    uint8_t *compact = clarus_datac_alloc(dc, size);
    uint8_t *data = clarus_datac_alloc(dc, size);
    uint32_t *starts = clarus_datac_alloc(dc, (size_t)m->nout * sizeof *starts);
    uint32_t *sizes = clarus_datac_alloc(dc, (size_t)m->nout * sizeof *sizes);
    clm_answers *a = clarus_datac_alloc(dc, sizeof *a);
    if (!clarus_clm_answers_begin(a, count, data, size / 4u))
        return false;
    for (int i = 0; i < m->nout; i++) {
        const outdef *o = m->out + i;
        if (!unbound(o) && !(o->select && o->select->fused))
            continue;
        starts[i] = at;
        uint32_t before = a->used, groups = a->groups;
        for (uint32_t j = 0; j < 2u * (uint32_t)o->nleaf - 1u; j++) {
            uint32_t start = pos;
            uint8_t op;
            uint16_t feat;
            int32_t arg;
            if (!clm_row_token(CLARUS_CLM_FORMAT_SHORT, code, size, &pos, &op, &feat, &arg))
                return false;
            if (op == CLM_N_LEAF) {
                unsigned n = clarus_clm_intern(a, ordinal, arg, compact + at, size - at);
                if (!n)
                    return false;
                at += n;
            } else {
                if (pos - start > size - at)
                    return false;
                memcpy(compact + at, code + start, pos - start);
                at += pos - start;
            }
            ordinal++;
        }
        sizes[i] = at - starts[i] + 2u * (a->used - before) + 4u * (a->groups - groups);
        if (!groups)
            sizes[i] += 4u;  /* directory sentinel */
        if (ordinal == count)
            sizes[i] += 2u * (a->used & 1u);  /* final padding */
    }
    uint32_t words = (a->used + 1u) / 2u;
    if (pos != size || ordinal != count || words * 4u >= size - at)
        return false;
    memcpy(blob_add(b, CLM_T_BITS, words), data, words * 4u);
    memcpy(b->tab[CLM_T_NODE], compact, at);
    b->n[CLM_T_NODE] = at;
    for (int i = 0; i < m->nout; i++) {
        offsets[i] = starts[i];
        if (m->out[i].select && m->out[i].select->fused)
            m->out[i].select->program_bytes = sizes[i];
    }
    return true;
}

/* Limit the code to eight bits using package-merge. The leaves at
   each length are in increasing frequency order. Pair adjacent items
   from the previous length, then merge those pairs with the leaves. */
typedef struct code_weight {
    uint64_t weight;
    int symbol;  /* -1 for a pair */
} code_weight;

static int by_weight(const void *pa, const void *pb)
{
    const code_weight *a = pa, *b = pb;
    if (a->weight != b->weight)
        return a->weight < b->weight ? -1 : 1;
    return a->symbol - b->symbol;
}

static bool limit_codes(model *m, const uint32_t *freq, clm_codes *book)
{
    enum { LEVELS = 8, LIMIT = 2 * CLM_SYMBOLS };
    code_weight *list = clarus_datac_alloc(m->dc, LEVELS * LIMIT * sizeof *list);
    unsigned n = 0;
    for (unsigned i = 0; i < CLM_SYMBOLS; i++)
        if (freq[i])
            list[n++] = (code_weight){ freq[i], (int)i };
    if (n < 2)
        return false;
    qsort(list, n, sizeof *list, by_weight);
    unsigned count = n;
    for (unsigned level = 1; level < LEVELS; level++) {
        code_weight *out = list + level * LIMIT;
        const code_weight *prior = out - LIMIT;
        unsigned i = 0, j = 0, used = 0;
        while (i < n || j + 1u < count) {
            uint64_t pair = j + 1u < count ? prior[j].weight + prior[j + 1u].weight : UINT64_MAX;
            if (i < n && list[i].weight <= pair) {
                out[used++] = list[i++];
            } else {
                out[used++] = (code_weight){ pair, -1 };
                j += 2;
            }
        }
        count = used;
    }
    /* Every selected pair selects two items at the preceding length.
       The number of selected leaves for a symbol is its code length. */
    unsigned take = 2 * (n - 1u);
    uint8_t lengths[CLM_CODE_BYTES] = { 0 };
    for (unsigned level = LEVELS; level-- > 0;) {
        unsigned pairs = 0;
        for (unsigned i = 0; i < take; i++) {
            int sym = list[level * LIMIT + i].symbol;
            if (sym < 0)
                pairs++;
            else
                lengths[sym / 2] += (uint8_t)(1u << (4 * (sym & 1)));
        }
        take = 2 * pairs;
    }
    return clarus_clm_codes(book, lengths);
}

static bool measure_prefixes(model *m, blob *b, uint32_t format, clm_codes *book)
{
    uint32_t freq[CLM_SYMBOLS] = { 0 };
    uint32_t first = CLM_HOT_SETS, next = first, i = 0;
    const uint8_t *code = b->tab[CLM_T_NODE];
    uint32_t size = b->n[CLM_T_NODE];
    for (uint32_t pos = 0; pos < size; i++) {
        if (i % CLM_ANSWER_GROUP == 0)
            first = next;
        uint8_t tag = code[pos], op;
        uint16_t feat;
        int32_t arg;
        if (!clm_row_token(format, code, size, &pos, &op, &feat, &arg))
            return false;
        if (op == CLM_N_LEAF)
            continue;
        uint32_t value = op == CLM_N_IN ? (uint32_t)arg : clm_zz_encode(arg);
        if (op == CLM_N_IN && value == next)
            next++;
        freq[clarus_clm_symbol(tag, first, &value)]++;
    }
    return limit_codes(m, freq, book);
}

/* Try the split bit streams on dense guard-indexed programs. Keep
   the byte layout if any field would overflow, a page cannot be
   indexed, or the complete representation would grow. */
static bool pack_bit_rows(model *m, blob *b, uint32_t format, uint32_t count, const clm_codes *book)
{
    uint32_t size = b->n[CLM_T_NODE], words = clm_row_words(format, count);
    if (!size || words > b->n[CLM_T_YES])
        return false;
    uint8_t *packed = clarus_datac_alloc(m->dc, size);
    uint8_t *index = clarus_datac_alloc(m->dc, words * sizeof(uint32_t));
    clm_out *original = (clm_out *)(void *)b->tab[CLM_T_OUT];
    clm_out *outs = clarus_datac_alloc(m->dc, m->nout * sizeof *outs);
    memcpy(outs, original, m->nout * sizeof *outs);
    clm_bit_writer *w = clarus_datac_alloc(m->dc, sizeof *w);
    clm_bit_header layout = { .count = count };
    clm_values *v = clm_values_format(format) ? clarus_datac_alloc(m->dc, sizeof *v) : NULL;
    uint8_t *pool = NULL;
    uint32_t len = 0, pool_words = b->n[CLM_T_BITS];
    const uint8_t *code = b->tab[CLM_T_NODE];
    for (unsigned pass = 0; pass < 2; pass++) {
        if (!clarus_clm_bit_begin(w, pass ? packed : NULL, len, layout, book) ||
            (v && !clarus_clm_values_begin(w, v, pool, pool_words)))
            return false;
        uint32_t pos = 0, rows = 0;
        int output = 0;
        for (uint32_t i = 0; i < count; i++) {
            if (pass) {
                while (output < m->nout && !clm_rows(outs[output].type))
                    output++;
                if (output < m->nout && outs[output].b == i) {
                    if (rows >= 256u)
                        return false;
                    outs[output++].a = w->gp | (rows++ << 24);
                }
            }
            uint32_t start = pos;
            uint8_t op;
            uint16_t feat;
            int32_t arg;
            if (!clm_row_token(format, code, size, &pos, &op, &feat, &arg))
                return false;
            uint32_t value = op == CLM_N_LEAF || op == CLM_N_IN ? (uint32_t)arg : clm_zz_encode(arg);
            if (v && op == CLM_N_LEAF) {
                if (!clarus_clm_answer(b->tab[CLM_T_BITS], b->n[CLM_T_BITS], i, &arg))
                    return false;
                value = (uint16_t)arg;
            }
            if (!clarus_clm_bit_put(w, op == CLM_N_LEAF ? 0 : code[start], feat, value))
                return false;
        }
        if (pos != size)
            return false;
        if (!pass) {
            layout.guard_bits = w->gp;
            layout.answer_bits = w->ap;
            len = clarus_clm_bit_size(&layout) + clm_prefix_bytes(format);
            if (book) {
                clm_bit_header uniform = layout;
                uniform.guard_bits = w->plain_guards;
                if (len >= clarus_clm_bit_size(&uniform))
                    return false;
            }
            if (len > size)
                return false;
            if (v) {
                /* Compare both streams together. Moving bits between
                   the local ID and the exception list can grow either. */
                clm_bit_header plain = layout;
                plain.answer_bits = v->plain;
                pool_words = (v->used + 3u) / 4u + 1u;
                if (len + 4ull * pool_words >= clarus_clm_bit_size(&plain) + clm_prefix_bytes(format) + 4ull * b->n[CLM_T_BITS])
                    return false;
                pool = clarus_datac_alloc(m->dc, 4u * pool_words);
            }
        }
    }
    if (!len || len + 4ull * (pool_words + words) >= size + 4ull * (b->n[CLM_T_BITS] + b->n[CLM_T_YES]) ||
        !clarus_clm_row_index(format, packed, len, index, words))
        return false;

    const clm_bit_header *header = (const clm_bit_header *)(const void *)packed;
    uint32_t old_end = size, end = len;
    for (int i = m->nout; i-- > 0;) {
        if (!clm_rows(outs[i].type))
            continue;
        uint32_t start = clm_bit_start(format, header, outs + i);
        dc_select *s = m->out[i].select;
        if (s)
            s->program_bytes = s->program_bytes - (old_end - original[i].a) + (end - start);
        old_end = original[i].a;
        end = start;
        original[i].a = outs[i].a;
    }
    if (v) {
        b->n[CLM_T_BITS] = 0;
        memcpy(blob_add(b, CLM_T_BITS, pool_words), pool, pool_words * 4u);
    }
    memcpy(b->tab[CLM_T_NODE], packed, len);
    memcpy(b->tab[CLM_T_YES], index, words * sizeof(uint32_t));
    b->n[CLM_T_NODE] = len;
    b->n[CLM_T_YES] = words;
    return true;
}

static uint32_t choose_bit_rows(model *m, blob *b, uint32_t format, uint32_t count)
{
    uint32_t bits = format | CLARUS_CLM_BIT_ROWS;
    clm_codes *book = clarus_datac_alloc(m->dc, sizeof *book);
    if (measure_prefixes(m, b, format, book)) {
        uint32_t prefix = bits | CLARUS_CLM_PREFIX;
        if (pack_bit_rows(m, b, prefix | CLARUS_CLM_VALUES, count, book))
            return prefix | CLARUS_CLM_VALUES;
        if (pack_bit_rows(m, b, prefix, count, book))
            return prefix;
    }
    if (pack_bit_rows(m, b, bits | CLARUS_CLM_VALUES, count, NULL))
        return bits | CLARUS_CLM_VALUES;
    return pack_bit_rows(m, b, bits, count, NULL) ? bits : format;
}

/* Share the position list with the preceding check. Remember the first
   literal occurrence of each value vector, independent of the output
   and of the feature positions to which these values apply. */
static bool write_checks(model *m, blob *b, bool compact)
{
    nmap prior = { 0 };
    uint8_t keys[CLARUS_CLM_POS_MAX];
    int width = -1;
    blob_uleb(b, CLM_T_CHECK, (uint32_t)m->ncheck);
    for (int i = 0; i < m->ncheck; i++) {
        const checkdef *c = &m->check[i];
        const outdef *o = &m->out[c->out];
        bool form = o->what == OUT_FORM;
        int32_t want = o->what == OUT_TREE && o->type == CLM_O_TREE_REC ? o->pool->rec[c->want].index : c->want;
        uint32_t tag = (uint32_t)c->out, back = 0;
        bool same = false;
        int32_t *values = NULL;
        int old = -1;
        size_t bytes = (size_t)c->n * sizeof *values;
        if (compact) {
            if (c->n > CLARUS_CLM_POS_MAX || tag > UINT32_MAX >> 2)
                return false;
            same = width == c->n;
            width = c->n;
            if (bytes)
                values = clarus_datac_alloc(m->dc, bytes);
            for (int k = 0; k < c->n; k++) {
                uint8_t pos = (uint8_t)(form ? k : c->in[2 * k]);
                same = same && keys[k] == pos;
                keys[k] = pos;
                values[k] = form ? c->in[k] : c->in[2 * k + 1];
            }
            if (bytes)
                old = map_get(&prior, values, bytes);
            if (old >= 0) {
                uint32_t distance = b->n[CLM_T_CHECK] - (uint32_t)old;
                if (uleb_len(distance) < (uint32_t)c->n)
                    back = distance;
            }
            tag = (tag << 2) | (same ? CLM_SAME_KEYS : 0u) | (back ? CLM_PRIOR_VALUES : 0u);
        }
        blob_uleb(b, CLM_T_CHECK, tag);
        if (!same) {
            blob_uleb(b, CLM_T_CHECK, (uint32_t)c->n);
            if (compact && c->n)
                memcpy(blob_add(b, CLM_T_CHECK, (uint32_t)c->n), keys, (size_t)c->n);
        }
        if (back) {
            blob_uleb(b, CLM_T_CHECK, back);
        } else if (compact) {
            if (bytes && old < 0 && b->n[CLM_T_CHECK] <= INT32_MAX)
                map_put(m->dc, &prior, values, bytes, (int)b->n[CLM_T_CHECK]);
            for (int k = 0; k < c->n; k++)
                blob_uleb(b, CLM_T_CHECK, clm_check_code(clm_zz_encode(values[k])));
        } else {
            for (int k = 0; k < c->n; k++) {
                if (!form)
                    *(uint8_t *)blob_add(b, CLM_T_CHECK, 1) = (uint8_t)c->in[2 * k];
                blob_uleb(b, CLM_T_CHECK, clm_zz_encode(form ? c->in[k] : c->in[2 * k + 1]));
            }
        }
        blob_uleb(b, CLM_T_CHECK, clm_zz_encode(want));
        blob_uleb(b, CLM_T_CHECK, c->entry + 1u);
    }
    return true;
}

static uint8_t *write_model(model *m, size_t *size)
{
    clarus_datac *dc = m->dc;
    blob b;
    clm_hdr *h;
    uint8_t *out;
    size_t at = sizeof *h;
    uint32_t bound = CLARUS_FNV_SEED;
    bool rows = false, compact = false;
    uint32_t format = CLARUS_CLM_FORMAT;
    clm_guard dictionary[CLM_DENSE_COUNT];
    uint8_t feature_map[CLM_MAP_BYTES];

    for (int i = 0; i < m->nout; i++)
        if ((m->out[i].select && m->out[i].select->fused) || unbound(m->out + i))
            rows = true;
    memset(&b, 0, sizeof b);
    write_records(m, &b);

    for (int i = 0; i < m->nfeat; i++) {
        const feature *ft = &m->feat[i];
        clm_use *u = blob_add(&b, CLM_T_USE, 1);
        clarus_clm_feat as;

        u->set = (uint8_t)ft->set;
        u->kind = (uint8_t)ft->kind;
        u->domain = ft->voc != NULL ? (uint8_t)ft->voc->domain : CLARUS_FD_NONE;
        u->pos = (uint32_t)ft->pos;
        u->name = blob_str(&b, ft->name);
        as.name = ft->name;
        as.kind = u->kind;
        as.domain = u->domain;
        bound = clarus_clm_feat_hash(bound, ft->set, ft->pos, &as);
    }

    /* Deduplicate active masks before assigning operand numbers. */
    uint32_t *set_remap = clarus_datac_alloc(dc, (size_t)(m->nsetused + 1) * sizeof *set_remap);
    if (m->nsetused > 0) {
        uint32_t *first = rows ? clarus_datac_alloc(dc, (size_t)m->nsetused * sizeof *first) : NULL;
        const uint32_t *live = rows ? program_sets(m, first) : NULL;
        const setdef **by_idx = clarus_datac_alloc(dc, (size_t)m->nsetused * sizeof *by_idx);
        uint32_t cap = 64, nuniq = 0;
        uint32_t *htab;
        uint32_t *tmp = NULL;
        size_t tmp_cap = 0;

        for (int i = 0; i < m->nset; i++)
            if (m->set[i].index >= 0)
                by_idx[m->set[i].index] = &m->set[i];
        while (cap < (uint32_t)m->nsetused * 2u)
            cap *= 2u;
        htab = clarus_datac_alloc(dc, (size_t)cap * sizeof *htab);
        for (int old = 0; old < m->nsetused; old++) {
            if (live && !live[old]) {
                set_remap[old] = UINT32_MAX;
                continue;
            }
            const setdef *s = by_idx[old];
            uint32_t nbits = 0, nwords, nloose = 0, tot, sh, slot;

            for (int k = 0; k < s->n; k++) {
                if (s->val[k] >= 0 && s->val[k] < 4096) {
                    if ((uint32_t)s->val[k] + 1 > nbits)
                        nbits = (uint32_t)s->val[k] + 1;
                } else {
                    nloose++;
                }
            }
            if (nloose > 65535u) {
                ERR(m, s->line, "set '%s' has too many loose values", s->name);
                continue;
            }
            nwords = (nbits + 31u) / 32u;
            tot = nwords + nloose;
            if (tot > tmp_cap) {
                tmp_cap = (size_t)tot + 64;
                tmp = dc_grow(tmp, tmp_cap * sizeof *tmp);
            }
            if (nwords > 0)
                memset(tmp, 0, (size_t)nwords * sizeof *tmp);
            {
                uint32_t li = 0;

                for (int k = 0; k < s->n; k++) {
                    if (s->val[k] >= 0 && s->val[k] < 4096)
                        tmp[(uint32_t)s->val[k] / 32u] |= 1u << ((uint32_t)s->val[k] % 32u);
                    else
                        tmp[nwords + li++] = (uint32_t)s->val[k];
                }
            }
            if (nloose > 1)
                qsort(tmp + nwords, (size_t)nloose, sizeof(int32_t), by_value);
            sh = CLARUS_FNV_SEED;
            sh = clarus_pack_hash(&nbits, sizeof nbits, sh);
            sh = clarus_pack_hash(&nloose, sizeof nloose, sh);
            if (tot > 0)
                sh = clarus_pack_hash(tmp, (size_t)tot * sizeof *tmp, sh);
            for (slot = sh & (cap - 1u); htab[slot] != 0; slot = (slot + 1u) & (cap - 1u)) {
                uint32_t uid = htab[slot] - 1u;
                const clm_set_v2 *es = (const clm_set_v2 *)(const void *)b.tab[CLM_T_SET] + uid;

                if (es->nbits == nbits && es->nloose == nloose &&
                    (tot == 0 || memcmp((const uint32_t *)(const void *)b.tab[CLM_T_BITS] + es->bits,
                                        tmp, (size_t)tot * sizeof *tmp) == 0)) {
                    set_remap[old] = uid;
                    goto next_set;
                }
            }
            {
                clm_set_v2 *es = blob_add(&b, CLM_T_SET, 1);

                es->nbits = (uint16_t)nbits;
                es->nloose = (uint16_t)nloose;
                es->bits = b.n[CLM_T_BITS];
                if (tot > 0)
                    memcpy(blob_add(&b, CLM_T_BITS, tot), tmp, (size_t)tot * sizeof *tmp);
                htab[slot] = nuniq + 1u;
                set_remap[old] = nuniq++;
            }
        next_set:;
        }
        free(tmp);

        /* Give frequent masks short IDs. Ordered rows number the remaining masks
           by first use so the filter can signal the next one with a single byte.
           Earlier formats group similar masks to compress the mask table. */
        if (nuniq > 1) {
            set_sort_ent *ord = dc_grow(NULL, (size_t)nuniq * sizeof *ord);
            const clm_set_v2 *old_sets = (const clm_set_v2 *)(const void *)b.tab[CLM_T_SET];
            const uint32_t *old_bits = (const uint32_t *)(const void *)b.tab[CLM_T_BITS];
            uint32_t *inv = dc_grow(NULL, (size_t)nuniq * sizeof *inv);
            clm_set_v2 *new_sets = dc_grow(NULL, (size_t)nuniq * sizeof *new_sets);
            uint32_t *new_bits = b.n[CLM_T_BITS] > 0 ? dc_grow(NULL, (size_t)b.n[CLM_T_BITS] * sizeof *new_bits) : NULL;
            uint32_t nhot = rows ? CLM_HOT_SETS : 64u;
            if (nhot > nuniq)
                nhot = nuniq;
            uint32_t wpos = 0;

            for (uint32_t u = 0; u < nuniq; u++) {
                uint32_t nw = ((uint32_t)old_sets[u].nbits + 31u) / 32u + (uint32_t)old_sets[u].nloose;

                ord[u].uid = u;
                ord[u].freq = 0;
                ord[u].first = UINT32_MAX;
                ord[u].nbits = old_sets[u].nbits;
                ord[u].nloose = old_sets[u].nloose;
                ord[u].words = nw;
                ord[u].wptr = nw > 0 ? old_bits + old_sets[u].bits : NULL;
            }
            if (live) {
                for (int old = 0; old < m->nsetused; old++)
                    if (live[old]) {
                        set_sort_ent *e = ord + set_remap[old];
                        e->freq += live[old];
                        if (first[old] && first[old] < e->first)
                            e->first = first[old];
                    }
            } else {
                for (int i = 0; i < m->nout; i++) {
                    const outdef *o = &m->out[i];
                    if (o->what != OUT_TREE)
                        continue;
                    for (int k = o->first; k < o->first + o->nnode; k++)
                        if (m->node[k].op == CLM_N_IN)
                            ord[set_remap[m->node[k].arg]].freq++;
                }
            }
            qsort(ord, (size_t)nuniq, sizeof *ord, cmp_set_by_freq);
            if (nuniq > nhot)
                qsort(ord + nhot, (size_t)(nuniq - nhot), sizeof *ord, rows ? cmp_set_by_first : cmp_set_by_bits);
            for (uint32_t ni = 0; ni < nuniq; ni++) {
                inv[ord[ni].uid] = ni;
                new_sets[ni].nbits = ord[ni].nbits;
                new_sets[ni].nloose = ord[ni].nloose;
                new_sets[ni].bits = wpos;
                if (ord[ni].words > 0) {
                    memcpy(new_bits + wpos, ord[ni].wptr, (size_t)ord[ni].words * sizeof *new_bits);
                    wpos += ord[ni].words;
                }
            }
            memcpy(b.tab[CLM_T_SET], new_sets, (size_t)nuniq * sizeof *new_sets);
            if (wpos > 0)
                memcpy(b.tab[CLM_T_BITS], new_bits, (size_t)wpos * sizeof *new_bits);
            for (int old = 0; old < m->nsetused; old++)
                if (set_remap[old] != UINT32_MAX)
                    set_remap[old] = inv[set_remap[old]];
            free(new_bits);
            free(new_sets);
            free(inv);
            free(ord);
        }
    }

    for (int i = 0; i < m->nshape; i++) {
        clm_shape *es = blob_add(&b, CLM_T_SHAPE, 1);

        es->first = b.n[CLM_T_TFORM];
        es->count = (uint32_t)m->shape[i].n;
        if (m->shape[i].n > 0)
            memcpy(blob_add(&b, CLM_T_TFORM, (uint32_t)m->shape[i].n), m->shape[i].tf,
                   (size_t)m->shape[i].n * sizeof m->shape[i].tf[0]);
    }

    /* The tables, their keys in ascending order and their rows with them. */
    for (int i = 0; i < m->ntable; i++) {
        const tabledef *t = &m->table[i];
        clm_table *et = blob_add(&b, CLM_T_TABLE, 1);
        int32_t *rk = clarus_datac_alloc(dc, (size_t)(t->nrow + 1) * sizeof *rk);
        int32_t *ck = clarus_datac_alloc(dc, (size_t)(t->ncol + 1) * sizeof *ck);
        int32_t *cell;
        uint32_t k1, k2, val;

        memcpy(rk, t->rowkey, (size_t)t->nrow * sizeof *rk);
        qsort(rk, (size_t)t->nrow, sizeof *rk, by_value);
        if (t->two) {
            memcpy(ck, t->colkey, (size_t)t->ncol * sizeof *ck);
            qsort(ck, (size_t)t->ncol, sizeof *ck, by_value);
        }
        k1 = blob_ints(&b, rk, t->nrow);
        k2 = blob_ints(&b, ck, t->two ? t->ncol : 0);
        val = b.n[CLM_T_INT];
        cell = blob_add(&b, CLM_T_INT, (uint32_t)(t->nrow * t->ncol));
        for (int r = 0; r < t->nrow; r++)
            for (int c = 0; c < t->ncol; c++) {
                int sr = 0, sc = 0;     /* where the row and the column stand after sorting */

                while (rk[sr] != t->rowkey[r])
                    sr++;
                while (t->two && ck[sc] != t->colkey[c])
                    sc++;
                cell[sr * t->ncol + sc] = t->val[(size_t)r * (size_t)t->ncol + (size_t)c];
            }
        et = (clm_table *)(void *)b.tab[CLM_T_TABLE] + i;
        et->n1 = (uint32_t)t->nrow;
        et->k1 = k1;
        et->n2 = t->two ? (uint32_t)t->ncol : 0;
        et->k2 = k2;
        et->val = val;
        et->f1 = t->f1 != NULL ? (uint16_t)t->f1->pos : CLM_NO_FEAT;
        et->f2 = t->f2 != NULL ? (uint16_t)t->f2->pos : CLM_NO_FEAT;
    }

    if (m->nstep > 0)
        memcpy(blob_add(&b, CLM_T_STEP, (uint32_t)m->nstep), m->step, (size_t)m->nstep * sizeof *m->step);

    /* Store both the byte offset and the token ordinal for the row index. */
    {
        uint32_t *row_off = clarus_datac_alloc(dc, (size_t)(m->nout + 1) * sizeof *row_off);
        uint32_t *row_start = clarus_datac_alloc(dc, (size_t)(m->nout + 1) * sizeof *row_start);
        uint32_t ordinal = 0;

        for (int i = 0; i < m->nout; i++) {
            const outdef *o = &m->out[i];

            if (o->what != OUT_TREE || o->setting || o->accent || (o->select && !o->select->fused))
                continue;
            row_off[i] = b.n[CLM_T_NODE];
            row_start[i] = ordinal;
            write_rows(&b, m, o, set_remap);
            ordinal += 2u * (uint32_t)o->nleaf - 1u;
            if (o->select)
                o->select->program_bytes = b.n[CLM_T_NODE] - row_off[i];
        }
        if (rows) {
            compact = shorten_rows(m, &b, row_off, dictionary, NULL);
            format = compact ? CLARUS_CLM_FORMAT_SHORT : CLARUS_CLM_FORMAT_ROWS;
            uint32_t words = clm_row_words(format, ordinal);
            uint8_t *index = blob_add(&b, CLM_T_YES, words);
            if (compact && pack_masks(dc, &b)) {
                format = CLARUS_CLM_FORMAT_MASKS;
                uint32_t small = clm_row_words(CLARUS_CLM_FORMAT_PAGES, ordinal);
                /* An unusually deep program keeps the full-width index. */
                if (small < words && clarus_clm_row_index(CLARUS_CLM_FORMAT_PAGES,
                        b.tab[CLM_T_NODE], b.n[CLM_T_NODE], index, small)) {
                    format = CLARUS_CLM_FORMAT_PAGES;
                    b.n[CLM_T_YES] = small;
                    if (pack_answers(m, &b, ordinal, row_off)) {
                        format = shorten_rows(m, &b, row_off, dictionary, feature_map)
                               ? CLARUS_CLM_FORMAT_DENSE : CLARUS_CLM_FORMAT_ANSWERS;
                        if (!clarus_clm_row_index(format, b.tab[CLM_T_NODE], b.n[CLM_T_NODE], index, small))
                            ERR(m, 0, "could not index shared answers");
                    }
                }
            }
            if (!clm_paged_format(format) &&
                !clarus_clm_row_index(format, b.tab[CLM_T_NODE], b.n[CLM_T_NODE], index, words))
                ERR(m, 0, "could not index ordered rules");
        }

        for (int i = 0; i < m->nout; i++) {
            const outdef *o = &m->out[i];
            clm_out *eo = blob_add(&b, CLM_T_OUT, 1);

            eo->name = blob_str(&b, o->name);
            eo->unit = (uint8_t)o->unit;
            if (o->select && !o->select->fused) {
                dc_select *s = o->select;
                dc_select_order(s, set_remap);
                uint32_t bytes = write_clauses(NULL, o);
                eo->type = s->band ? CLM_O_BAND : (s->placement || s->timed) ? CLM_O_PLACE :
                           s->result == DC_RECORD ? CLM_O_SELECT :
                           s->result == DC_LENGTH ? CLM_O_LENGTH : s->result == DC_DURATION ? CLM_O_DURATION :
                           s->result == DC_COUNT ? CLM_O_COUNT : s->result == DC_HEIGHT ? CLM_O_HEIGHT : CLM_O_FLAG;
                eo->set = (uint8_t)o->set;
                eo->a = b.n[CLM_T_INT];
                clm_select header = stream_header(s);
                unsigned words = clm_header_words(&header);
                eo->b = words + s->header.total + (bytes + 3u) / 4u;
                s->program_bytes = 4u * eo->b;
                eo->c = (uint32_t)s->nentry;
                clm_select *p = blob_add(&b, CLM_T_INT, eo->b);
                *p = header;
                if (!p->rules) {
                    clm_select_ext *ext = (clm_select_ext *)(void *)p;
                    ext->terms_hi = (uint8_t)(s->header.terms >> 8);
                    ext->total_hi = (uint8_t)(s->header.total >> 8);
                    ext->rules = s->header.rules;
                }
                clm_guard *t = (clm_guard *)(void *)(p + words);
                write_tests(m, o, t, s->tests, s->header.total, set_remap);
                write_clauses((uint8_t *)(void *)(t + s->header.total), o);
                /* A pole and zero often share both their values and
                   timing. Keep one program when even the traces agree. */
                const clm_out *outs = (const clm_out *)(const void *)b.tab[CLM_T_OUT];
                for (int j = 0; j < i; j++) {
                    if (outs[j].type == eo->type && outs[j].b == eo->b &&
                        !memcmp(b.tab[CLM_T_INT] + 4u * outs[j].a, p, 4u * eo->b)) {
                        b.n[CLM_T_INT] = eo->a;
                        eo->a = outs[j].a;
                        break;
                    }
                }
            } else if (o->accent) {
                eo->type = CLM_O_MATCH;
                eo->set = (uint8_t)o->set;
                eo->a = (uint32_t)o->pool->rec[m->node[o->first].arg].index;
                eo->b = o->accent->size;
                eo->c = 1;
            } else if (o->setting && o->setting->guard) {
                const dc_guard *g = o->setting->guard;
                eo->type = CLM_O_GUARD;
                eo->set = (uint8_t)o->set;
                eo->a = b.n[CLM_T_INT];
                eo->b = clm_guard_words(g->result.total);
                eo->c = g->nentry;
                clm_result *p = blob_add(&b, CLM_T_INT, eo->b);
                clm_guard *t = (clm_guard *)(void *)(p + 1);
                *p = g->result;
                write_tests(m, o, t, g->tests, p->total, set_remap);
                memcpy(t + p->total, g->entries, 1u << p->total);
            } else if (o->setting) {
                eo->type = CLM_O_FIXED;
                eo->set = (uint8_t)o->set;
                eo->a = (uint32_t)o->setting->value;
                eo->b = 0;
                eo->c = 1;
            } else if (o->what == OUT_TREE) {
                eo->type = o->type == CLM_O_TREE_REC ? CLM_O_ROWS_REC : CLM_O_ROWS_INT;
                eo->set = (uint8_t)o->set;
                eo->a = row_off[i];
                eo->b = row_start[i];
                eo->c = (uint32_t)o->nleaf;
                if (!o->select && m->f->expected)
                    eo->source = CLM_SOURCE_EXPECTED;
                else if (!o->select && !m->inline_rows && !m->layout)
                    eo->source = CLM_SOURCE_IMPORTED;
            } else if (o->what == OUT_TABLE) {
                eo->type = CLM_O_TABLE;
                eo->set = o->table->set >= 0 ? (uint8_t)o->table->set : CLM_NO_SET;
                eo->a = (uint32_t)o->table_index;
            } else {
                eo->type = CLM_O_FORM;
                eo->set = CLM_NO_SET;
                eo->a = (uint32_t)o->first_step;
                eo->b = (uint32_t)o->nstep;
                eo->c = (uint32_t)o->nargs;
            }
        }
    }

    if (m->ncheck > 0) {
        write_checks(m, &b, false);
        if (format == CLARUS_CLM_FORMAT_PAGES ||
            (format == CLARUS_CLM_FORMAT_DENSE && b.n[CLM_T_RECVAL] <= UINT16_MAX)) {
            blob cases = { 0 };
            if (write_checks(m, &cases, true) && cases.n[CLM_T_CHECK] < b.n[CLM_T_CHECK]) {
                if (format == CLARUS_CLM_FORMAT_PAGES)
                    format = CLARUS_CLM_FORMAT_PAGE_CHECKS;
                else if (sound_masks(&b))
                    format = CLARUS_CLM_FORMAT_SOUNDS;
                else if (narrow_masks(&b))
                    format = CLARUS_CLM_FORMAT_CHECKS;
                if (clm_shared_checks(format)) {
                    free(b.tab[CLM_T_CHECK]);
                    b.tab[CLM_T_CHECK] = cases.tab[CLM_T_CHECK];
                    b.n[CLM_T_CHECK] = cases.n[CLM_T_CHECK];
                    cases.tab[CLM_T_CHECK] = NULL;
                }
            }
            free(cases.tab[CLM_T_CHECK]);
        }
    }

    if (rows) {
        const clm_out *outs = (const clm_out *)(const void *)b.tab[CLM_T_OUT];
        if (clm_shared_checks(format)) {
            uint32_t tokens = 0, candidate = format | CLARUS_CLM_GUARD_INDEX;
            for (int i = 0; i < m->nout; i++)
                if (clm_rows(outs[i].type))
                    tokens += 2u * outs[i].c - 1u;
            uint32_t words = clm_row_words(candidate, tokens);
            /* A block starts at a different depth in this layout.
               Keep the old index if any position or depth is too wide. */
            if (words < b.n[CLM_T_YES]) {
                uint8_t *index = clarus_datac_alloc(dc, words * sizeof(uint32_t));
                if (clarus_clm_row_index(candidate, b.tab[CLM_T_NODE], b.n[CLM_T_NODE], index, words)) {
                    memcpy(b.tab[CLM_T_YES], index, words * sizeof(uint32_t));
                    b.n[CLM_T_YES] = words;
                    format = candidate;
                    if (clm_dense_format(format))
                        format = choose_bit_rows(m, &b, format, tokens);
                }
            }
        }
        for (int i = 0; i < m->nout; i++) {
            const clm_out *o = &outs[i];
            if (clm_rows(o->type) && m->out[i].select) {
                uint32_t end = o->b + 2u * o->c - 1u;
                m->out[i].select->program_bytes += 4u * (clm_row_words(format, end) - clm_row_words(format, o->b));
            }
        }
    }

    if (compact) {
        unsigned count = 256u - clm_short_base(format);
        if (format == CLARUS_CLM_FORMAT_DENSE && narrow_masks(&b)) {
            format = CLARUS_CLM_FORMAT_SLIM;
            if (b.n[CLM_T_RECOFF] > 1 && b.n[CLM_T_RECVAL] <= UINT16_MAX)
                format = CLARUS_CLM_FORMAT_OFF16;
        }
        if (clm_dense_format(format))
            memcpy(blob_add(&b, CLM_T_INT, CLM_MAP_BYTES / 4u), feature_map, sizeof feature_map);
        memcpy(blob_add(&b, CLM_T_INT, count), dictionary, count * sizeof *dictionary);
    }

    if (clm_shared_checks(format) && narrow_times(&b))
        format |= CLARUS_CLM_TIME16;
    for (int t = 0; t < CLM_T_N; t++)
        at += ((size_t)clm_table_bytes(format, t, b.n[t]) + 3) & ~(size_t)3;
    if (at > 0x7FFFFFFFu) {
        ERR(m, 0, "the model is too large for a pack");
        at = sizeof *h;
        memset(b.n, 0, sizeof b.n);
    }
    out = clarus_datac_alloc(dc, at);
    h = (clm_hdr *)(void *)out;
    memcpy(h->magic, CLM_MAGIC, 4);
    h->format = format;
    h->size = (uint32_t)at;
    h->bound = bound;
    at = sizeof *h;
    for (int t = 0; t < CLM_T_N; t++) {
        size_t bytes = (size_t)clm_table_bytes(format, t, b.n[t]);

        h->tab[t].off = (uint32_t)at;
        h->tab[t].n = b.n[t];
        if (t == CLM_T_RECOFF && clm_offset16(format)) {
            const uint32_t *offsets = (const uint32_t *)(const void *)b.tab[t];
            uint16_t *small = (uint16_t *)(void *)(out + at);

            for (uint32_t i = 0; i < b.n[t]; i++)
                small[i] = (uint16_t)offsets[i];
        } else if (bytes > 0) {
            memcpy(out + at, b.tab[t], bytes);
        }
        at += (bytes + 3) & ~(size_t)3;
        free(b.tab[t]);
    }
    *size = at;
    return out;
}

/* ---- the model's own check lines, through the engine's evaluator ----------------------------- */

static void run_checks(model *m, const clarus_clm *e)
{
    for (int i = 0; i < m->ncheck; i++) {
        const checkdef *c = &m->check[i];
        const outdef *o = &m->out[c->out];
        int32_t feat[CLARUS_CLM_POS_MAX];
        int32_t got = 0;
        uint32_t entry = CLM_NO_ENTRY;
        int rc;

        if (o->what == OUT_FORM) {
            rc = clarus_clm_form(e, c->out, c->in, c->n, &got);
            if (rc != CLARUS_E_OK)
                ERR(m, c->line, "check: form '%s' gives no value for these inputs", o->name);
            else if (got != c->want)
                ERR(m, c->line, "check: form '%s' gives %d, and the line says %d", o->name, (int)got, (int)c->want);
            continue;
        }
        memset(feat, 0, sizeof feat);
        for (int k = 0; k < c->n; k++)
            feat[c->in[2 * k]] = c->in[2 * k + 1];
        if (o->accent) {
            clarus_match program;
            if (c->want != m->node[o->first].arg ||
                !clarus_clm_program(e, c->out, o->accent->code[1] != 0, &program) ||
                program.size != o->accent->size || memcmp(program.code, o->accent->code, program.size)) {
                ERR(m, c->line, "check disagrees with accent program '%s'", o->name);
                continue;
            }
            entry = 0;
        } else if (o->what == OUT_TREE && o->type == CLM_O_TREE_REC) {
            const record *want = &o->pool->rec[c->want];
            int width = 0;
            const int16_t *row = clarus_clm_record(e, c->out, feat, &width, &entry);

            if (row == NULL || width != want->n || (width > 0 && memcmp(row, want->val, (size_t)width * sizeof *row) != 0)) {
                ERR(m, c->line, "check: tree '%s' does not answer record '%s' here (it answers entry %u)",
                    o->name, want->name, (unsigned)entry);
                continue;
            }
        } else {
            rc = clarus_clm_int(e, c->out, feat, &got, &entry);
            if (rc != CLARUS_E_OK) {
                ERR(m, c->line, "check: '%s' has no answer for these features", o->name);
                continue;
            }
            if (got != c->want) {
                ERR(m, c->line, "check: '%s' answers %d (entry %u), and the line says %d", o->name, (int)got,
                    (unsigned)entry, (int)c->want);
                continue;
            }
        }
        if (c->entry != CLM_NO_ENTRY && c->entry != entry)
            ERR(m, c->line, "check: '%s' answers from entry %u, and the line says entry %u", o->name,
                (unsigned)entry, (unsigned)c->entry);
    }
}

/* What --explain wants to know of the text: the line of every entry and node, and the symbols a
   feature's values may be written with. */
static void remember(model *m, const char *section)
{
    clarus_datac *dc = m->dc;
    dc_dbg_model *d = clarus_datac_alloc(dc, sizeof *d);

    d->section = clarus_datac_strdup(dc, section);
    d->file = m->f;
    d->nuse = m->nfeat;
    d->use = clarus_datac_alloc(dc, (size_t)(m->nfeat + 1) * sizeof *d->use);
    for (int i = 0; i < m->nfeat; i++) {
        d->use[i].name = m->feat[i].name;
        d->use[i].set = m->feat[i].set;
        d->use[i].pos = m->feat[i].pos;
        d->use[i].sym = m->feat[i].voc != NULL ? m->feat[i].voc->sym : NULL;
        d->use[i].nsym = m->feat[i].voc != NULL ? m->feat[i].voc->nsym : 0;
    }
    d->nout = m->nout;
    d->out = clarus_datac_alloc(dc, (size_t)(m->nout + 1) * sizeof *d->out);
    for (int i = 0; i < m->nout; i++) {
        const outdef *o = &m->out[i];
        dc_dbg_out *x = &d->out[i];

        x->name = o->name;
        if (o->select) {
            x->source = o->select->file->path;
            x->nnode = o->select->header.rules;
            x->node_line = o->select->lines;
            x->contour_line = o->select->contour_line;
            x->decline = o->select->decline;
        } else if (o->accent) {
            x->source = dc->accents->path;
            x->nentry = 1;
            x->entry_line = o->accent->line;
            x->nnode = (int)o->accent->size;
            x->node_line = o->accent->line;
        } else if (o->setting) {
            x->source = o->setting->file->path;
            x->nentry = o->setting->guard ? (int)o->setting->guard->nentry : 1;
            x->entry_line = clarus_datac_alloc(dc, (size_t)x->nentry * sizeof *x->entry_line);
            for (int k = 0; k < x->nentry; k++)
                x->entry_line[k] = o->setting->line;
        } else if (o->what == OUT_TREE) {
            x->nnode = o->nnode;
            x->node_line = m->node_line + o->first;
            x->nentry = o->nleaf;
            x->entry_line = clarus_datac_alloc(dc, (size_t)(o->nleaf + 1) * sizeof *x->entry_line);
            for (int k = o->first; k < o->first + o->nnode; k++)
                if (m->node[k].op == CLM_N_LEAF)
                    x->entry_line[m->node[k].no] = m->node_line[k];
        } else if (o->what == OUT_TABLE) {
            /* A cell's entry number counts rows in key order; its line is its row's. */
            const tabledef *t = o->table;

            x->nentry = t->nrow * t->ncol;
            x->entry_line = clarus_datac_alloc(dc, (size_t)(x->nentry + 1) * sizeof *x->entry_line);
            for (int r = 0; r < t->nrow; r++) {
                int rank = 0;

                for (int k = 0; k < t->nrow; k++)
                    rank += t->rowkey[k] < t->rowkey[r];
                for (int c = 0; c < t->ncol; c++)
                    x->entry_line[rank * t->ncol + c] = t->row_line[r];
            }
        }
    }
    d->next = dc->dbg;
    dc->dbg = d;
}

/* ---- the back end ---------------------------------------------------------------------------- */

static dc_reference *read_reference(model *m, const outdef *o)
{
    /* The layout assigns IDs in first-use order. Build the reverse
       index once before binding any rule sets. Store indices because
       appending new conditions can move the declaration array. */
    if (!m->set_order && m->nsetused) {
        m->set_order = clarus_datac_alloc(m->dc, (size_t)m->nsetused * sizeof *m->set_order);
        for (int k = 0; k < m->nset; k++)
            if (m->set[k].index >= 0)
                m->set_order[m->set[k].index] = k;
    }
    const char *names[CLARUS_CLM_POS_MAX] = { NULL };
    for (int k = 0; k < m->nfeat; k++)
        if (m->feat[k].set == o->set)
            names[m->feat[k].pos] = m->feat[k].name;
    dc_reference *ref = clarus_datac_alloc(m->dc, (size_t)o->nnode * sizeof *ref);
    for (int j = 0; j < o->nnode; j++) {
        const clm_node *src = m->node + o->first + j;
        dc_reference *n = ref + j;
        n->test.op = src->op;
        n->test.arg = src->arg;
        if (src->op == CLM_N_LEAF) {
            n->entry = src->no;
            continue;
        }
        n->test.pos = src->feat;
        n->test.name = names[src->feat];
        if (src->op == CLM_N_IN) {
            const setdef *set = m->set + m->set_order[src->arg];
            n->test.members = set->val;
            n->test.n = set->n;
        }
    }
    return ref;
}

/* A held level refers to its time span by name. Resolve it to
   the model's shape vocabulary, appending a span on a new edit. */
static bool bind_span(model *m, dc_select *s, unsigned row, dc_action *a)
{
    clarus_clm_tform ends[2] = { { a->start, a->start, 0, 1, 0 }, { a->end, a->end, 0, 1, 0 } };
    int n = a->width - 1;
    if (s->placement || (s->band && n == 1))
        ends[0] = a->time;
    const clarus_clm_tform *points = a->points ? a->points : ends;
    size_t bytes = (size_t)n * sizeof *points;
    if (!m->shape_by_value.cap)
        for (int j = 0; j < m->nshape; j++) {
            const shapedef *shape = &m->shape[j];
            map_put(m->dc, &m->shape_by_value, shape->tf, (size_t)shape->n * sizeof *points, j);
        }
    int i = map_get(&m->shape_by_value, points, bytes);
    if (i < 0)
        i = m->nshape;
    if (i > INT16_MAX) {
        clarus_datac_error(m->dc, s->file, s->lines[row], "too many time shapes");
        return false;
    }
    if (i == m->nshape) {
        MORE(m, m->shape, m->nshape, m->capshape);
        shapedef *shape = &m->shape[m->nshape++];
        *shape = (shapedef){ .name = s->name, .n = n, .line = s->lines[row], .used = true };
        memcpy(shape->tf, points, bytes);
        map_put(m->dc, &m->shape_by_value, shape->tf, bytes, i);
    }
    a->values[0] = (int16_t)i;
    return true;
}

/* Intern an authored value in the output pool. A new measurement
   need not have appeared anywhere in the reference. */
static int action_record(model *m, int output, const dc_action *a, int line)
{
    outdef *o = &m->out[output];
    pooldef *p = o->pool;
    /* Several named records can have the same value. Match the first,
       including records already present before binding the rules. */
    if (!p->by_value.cap)
        for (int j = 0; j < p->nrec; j++) {
            const record *r = p->rec + j;
            map_put(m->dc, &p->by_value, r->val, (size_t)r->n * sizeof *r->val, j);
        }
    size_t bytes = (size_t)a->width * sizeof *a->values;
    int k = map_get(&p->by_value, a->values, bytes);
    if (k >= 0) {
        if (p->rec[k].tree < 0)
            p->rec[k].tree = output;
        return k;
    }
    MORE(m, p->rec, p->nrec, p->cap);
    record *r = &p->rec[p->nrec];
    *r = (record){ .name = o->name, .n = a->width, .line = line, .tree = output, .index = -1 };
    r->val = clarus_datac_alloc(m->dc, bytes);
    memcpy(r->val, a->values, bytes);
    map_put(m->dc, &p->by_value, r->val, bytes, p->nrec);
    return p->nrec++;
}

/* Number distinct choices in order of appearance. Level choices can
   pin a placement. Span choices have no frequency of their own. */
static unsigned band_choices(dc_select *s, unsigned begin, unsigned stop, unsigned *index)
{
    unsigned count = 0;
    for (unsigned j = begin; j < stop; j++) {
        const dc_action *a = &s->actions[j];
        unsigned i;
        for (i = 0; i < count; i++) {
            const dc_action *b = &s->actions[index[i]];
            if (a->values[1] == b->values[1] && a->values[2] == b->values[2] &&
                a->width == b->width && a->start == b->start && a->end == b->end &&
                !memcmp(&a->time, &b->time, sizeof a->time))
                break;
        }
        if (i == count)
            index[count++] = j;
        s->rules[j].result = i;
    }
    return count;
}

/* Combine the two decisions and intern each record in the usual pool. */
static bool bind_band(model *m, int output, dc_select *s)
{
    dc_band *b = s->band;
    unsigned *levels = clarus_datac_alloc(m->dc, s->header.rules * sizeof *levels);
    unsigned *spans = levels + b->split;
    b->levels = (uint16_t)band_choices(s, 0, b->split, levels);
    b->columns = (uint16_t)band_choices(s, b->split, s->header.rules, spans);
    unsigned n = (unsigned)b->columns * b->levels;
    /* Bound host memory by the maximum original three-column table. */
    if (n > (INT16_MAX + 1u) * CLM_BAND_SPANS) {
        clarus_datac_error(m->dc, s->file, s->line, "too many frequency and span pairs for %s", s->name);
        return false;
    }
    b->records = clarus_datac_alloc(m->dc, n * sizeof *b->records);
    b->pairs = clarus_datac_alloc(m->dc, n * sizeof *b->pairs);
    for (unsigned j = 0; j < n; j++) {
        unsigned row = levels[j / b->columns];
        const dc_action *level = &s->actions[row];
        unsigned form = level->width ? row : spans[j % b->columns];
        dc_action *a = b->pairs + j;
        *a = s->actions[form];
        a->values[1] = level->values[1];
        a->values[2] = level->values[2];
        if (!bind_span(m, s, form, a))
            return false;
        b->records[j] = (uint32_t)action_record(m, output, a, s->lines[row]);
    }
    return true;
}

static void bind_select(model *m, dc_select *s)
{
    clarus_datac *dc = m->dc;
    int output = nmap_get(&m->out_by_name, s->name);
    outdef *o = output < 0 ? NULL : m->out + output;
    if (o && o->select) {
        clarus_datac_error(dc, s->file, s->line, "duplicate rule program for %s", s->name);
        return;
    }
    if (s->result != DC_RECORD) {
        bool pitch = s->result == DC_OWNER || s->result == DC_COUNT || s->result == DC_HEIGHT;
        bool duration = s->result == DC_DURATION;
        int set = pitch ? CLARUS_FS_PITCH :
                  (duration ? strcmp(s->name, "lead") != 0 : !strcmp(s->name, "tail")) ? CLARUS_FS_DUR :
                  s->result == DC_LENGTH && strcmp(s->name, "pause.lead") ? CLARUS_FS_PAUSE : CLARUS_FS_LOCAL;
        /* lead.target is a flag even though the model declares the
           output in milliseconds. It never uses the speed formula. */
        int unit = pitch || s->result == DC_SPLIT ? CLM_U_INT : CLM_U_MS;
        if (!o || o->what != OUT_TREE || o->type != CLM_O_TREE_INT || o->unit != unit ||
            o->set != set || o->setting || (!duration && o->nleaf > UINT16_MAX) || dc->schema_file) {
            clarus_datac_error(dc, s->file, s->line, "expected a distinct %s output '%s'",
                               pitch ? "pitch" : "timing", s->name);
            return;
        }
        if (s->result == DC_HEIGHT) {
            int k = nmap_get(&m->out_by_name, "frame.tonal");
            const outdef *frame = k < 0 ? NULL : m->out + k;
            bool tonal = !strcmp(s->file->kind_arg, "tonal");
            if ((frame && (frame->what != OUT_TREE || frame->type != CLM_O_TREE_INT || frame->nnode != 1)) ||
                (frame ? (frame->setting ? frame->setting->value : m->node[frame->first].arg) : 0) != (int)tonal) {
                clarus_datac_error(dc, s->file, s->line, "height units disagree with the pitch frame");
                return;
            }
            if (tonal) {
                bool base = false;
                for (unsigned j = 0; j < s->header.rules; j++) {
                    if (!(s->rules[j].result & DC_FROM_CONTOUR))
                        continue;
                    if (!s->contour) {
                        clarus_datac_error(dc, s->file, s->lines[j], "base needs a contour for %s", s->name);
                        return;
                    }
                    base = true;
                }
                if (!base && s->contour) {
                    clarus_datac_error(dc, s->file, s->contour->line, "unused contour for %s", s->name);
                    return;
                }
            }
        }
        if (duration || !strcmp(s->name, "tail") || !strcmp(s->name, "pause.mark") || !strcmp(s->name, "pause.lead")) {
            int speed = nmap_get(&m->out_by_name, "speed.unit");
            if (speed >= 0 ? !m->out[speed].setting || m->out[speed].setting->value != s->units : s->units != 1) {
                clarus_datac_error(dc, s->file, s->line, "%s needs the timing model's units-per-ms", s->name);
                return;
            }
        }
    } else if (s->placement) {
        if (!o || o->what != OUT_TREE || o->type != CLM_O_TREE_REC || o->set != CLARUS_FS_PITCH ||
            o->unit != CLM_U_INT || !o->pool->shaped || strcmp(o->pool->name, "tforms") ||
            o->nleaf > UINT16_MAX || dc->schema_file) {
            clarus_datac_error(dc, s->file, s->line, "expected a pitch time output '%s'", s->name);
            return;
        }
    } else if (!o || o->what != OUT_TREE || o->type != CLM_O_TREE_REC || o->set != CLARUS_FS_LOCAL ||
        o->unit != CLM_U_INT || o->pool->shaped != s->shaped ||
        strcmp(o->pool->name, s->shaped ? "rec" : "vrec") ||
        o->nleaf > UINT16_MAX || dc->schema_file) {
        clarus_datac_error(dc, s->file, s->line, "expected a local target output '%s'", s->name);
        return;
    }
    s->feature_set = o->set;
    for (dc_select *part = s; part; part = part->contour) {
        for (unsigned j = 0; j < part->header.terms; j++) {
            dc_predicate *t = part->tests + j;
            feature *ft = feature_find(m, o->set, t->name);
            if (!ft) {
                clarus_datac_error(dc, part->file, part->line, "%s model lacks feature '%s'", m->name, t->name);
                return;
            }
            t->pos = ft->pos;
        }
    }
    s->nentry = o->nleaf;
    s->nref = o->nnode;
    s->ref = read_reference(m, o);
    for (int j = 0; j < s->nref + s->header.terms; j++) {
        dc_predicate *t;
        if (j < s->nref) {
            /* The edge sentinel (65535) cannot be a signed literal.
               Store wide equality tests as singleton sets. */
            t = &s->ref[j].test;
            if (t->op != CLM_N_EQ || (t->arg >= INT16_MIN && t->arg <= INT16_MAX))
                continue;
            t->members = clarus_datac_alloc(dc, sizeof *t->members);
            t->members[0] = t->arg;
            t->n = 1;
            t->op = CLM_N_IN;
        } else {
            t = s->tests + (j - s->nref);
            if (t->op != CLM_N_IN)
                continue;
        }
        feature *ft = feature_find(m, o->set, t->name);
        MORE(m, m->set, m->nset, m->capset);
        t->arg = m->nsetused++;
        m->set[m->nset++] = (setdef){ .name = t->name, .voc = ft->voc, .val = t->members,
                                      .n = t->n, .line = s->line, .index = t->arg };
    }
    if (s->band && !bind_band(m, output, s))
        return;
    for (unsigned j = 0; !s->band && s->result == DC_RECORD && j < s->header.rules; j++) {
        if ((s->shaped || s->placement) && !bind_span(m, s, j, &s->actions[j]))
            return;
        s->rules[j].result = (uint32_t)action_record(m, output, s->actions + j, s->lines[j]);
    }
    if (!dc_select_prepare(dc, s))
        return;
    o->select = s;
    for (int j = 0; j < m->ncheck; j++) {
        checkdef *c = &m->check[j];
        if (c->out != output)
            continue;
        int32_t v[CLARUS_CLM_POS_MAX] = { 0 };
        for (int k = 0; k < c->n; k++)
            v[c->in[2 * k]] = c->in[2 * k + 1];
        dc_select_vector(dc, s, v, &c->want, &c->entry);
    }
}

/* Bind only named features and sounds. Keep the original conditions
   on the host for proof and diagnostic numbering. */
static void bind_guard(model *m, int output, const dc_setting *d)
{
    clarus_datac *dc = m->dc;
    dc_guard *g = d->guard;
    outdef *o = output < 0 ? NULL : m->out + output;

    if (!o || o->what != OUT_TREE || o->set != CLARUS_FS_DUR || o->type != CLM_O_TREE_INT ||
        o->unit != CLM_U_INT || o->nleaf > (1 << CLM_G_MAX) || dc->schema_file) {
        clarus_datac_error(dc, d->file, d->line, "expected a small duration percentage output '%s'", d->name);
        return;
    }
    for (unsigned j = 0; j < g->result.terms; j++) {
        dc_predicate *p = g->tests + j;
        feature *ft = feature_find(m, o->set, p->name);
        if (!ft) {
            clarus_datac_error(dc, d->file, d->line, "timing model lacks feature '%s'", p->name);
            return;
        }
        p->pos = ft->pos;
        if (p->op == CLM_N_IN) {
            MORE(m, m->set, m->nset, m->capset);
            p->arg = m->nsetused++;
            m->set[m->nset++] = (setdef){ .name = p->name, .voc = ft->voc, .val = p->members,
                                         .n = p->n, .line = d->line, .index = p->arg };
        }
    }
    g->nentry = (unsigned)o->nleaf;
    g->nref = o->nnode;
    g->ref = read_reference(m, o);
    if (!dc_guard_prepare(dc, d))
        return;
    o->setting = d;
    for (int j = 0; j < m->ncheck; j++) {
        checkdef *c = &m->check[j];
        if (c->out != output)
            continue;
        int32_t v[CLARUS_CLM_POS_MAX] = { 0 };
        for (int k = 0; k < c->n; k++)
            v[c->in[2 * k]] = c->in[2 * k + 1];
        dc_guard_vector(dc, d, v, &c->want, &c->entry);
    }
}

/* Preserve the output number and entry zero for fixed settings. */
static void apply_settings(model *m, const dc_settings *settings)
{
    clarus_datac *dc = m->dc;
    int mark = nmap_get(&m->out_by_name, "pause.mark");
    int speed = nmap_get(&m->out_by_name, "speed.unit");

    for (int i = 0; i < settings->count; i++) {
        const dc_setting *d = &settings->items[i];
        int k = nmap_get(&m->out_by_name, d->name);
        outdef *o = k < 0 ? NULL : &m->out[k];

        if (d->guard) {
            bind_guard(m, k, d);
            continue;
        }
        if (!o || o->what != OUT_TREE || o->type != CLM_O_TREE_INT || o->nnode != 1 || o->unit != d->unit) {
            clarus_datac_error(dc, d->file, d->line, "expected a fixed %s output '%s' of the same unit", m->name, d->name);
            continue;
        }
        int32_t original = m->node[o->first].arg;
        o->setting = d;
        if (dc->check && d->value != original) {
            clarus_datac_error(dc, d->file, d->line, "%s differs from %s model (%d instead of %d)",
                               d->name, m->name, (int)d->value, (int)original);
            continue;
        }
        /* Verify existing expectations before adjusting the in-memory
           self-check vectors for a deliberately edited setting. */
        for (int j = 0; j < m->ncheck; j++) {
            checkdef *c = &m->check[j];
            if (c->out != k)
                continue;
            if (c->want != original)
                ERR(m, c->line, "check disagrees with reference setting '%s'", d->name);
            c->want = d->value;
        }
    }
    if (settings == &dc->duration && mark >= 0 && m->out[mark].setting && speed >= 0 && !m->out[speed].setting)
        clarus_datac_error(dc, m->out[mark].setting->file, 0, "punctuation-transition needs the timing model's units-per-ms");
}

/* Save the dense reference before replacing any record. A source may
   contain several selectors for one shared table. */
static void apply_accents(model *m)
{
    clarus_datac *dc = m->dc;
    dc_accent *table = clarus_datac_alloc(dc, (size_t)m->nout * sizeof *table);

    for (int i = 0; i < m->nout; i++) {
        outdef *o = m->out + i;
        if (o->what != OUT_TREE || o->type != CLM_O_TREE_REC || strcmp(o->pool->name, "law"))
            continue;
        if (o->nnode != 1 || o->pool->shaped) {
            ERR(m, o->line, "expected a single plain accent table for '%s'", o->name);
            return;
        }
        record *r = o->pool->rec + m->node[o->first].arg;
        table[i].name = o->name;
        table[i].ref = r->val;
        table[i].width = r->n;
        table[i].signature_only = m->layout && !m->f->expected;
    }
    int errors = clarus_datac_errors(dc);
    dc_accents_compile(dc, table, m->nout);
    if (clarus_datac_errors(dc) != errors)
        return;
    for (int i = 0; i < m->nout; i++) {
        if (!table[i].name)
            continue;
        outdef *o = m->out + i;
        record *r = o->pool->rec + m->node[o->first].arg;
        o->accent = &table[i];
        r->val = (int16_t *)(void *)table[i].code;
        r->n = (int)((table[i].size + 1u) / 2u);
    }
}

static void one_model(clarus_datac *dc, clarus_datac_file *f, const char *name)
{
    model *m = clarus_datac_alloc(dc, sizeof *m);
    char section[CLARUS_PACK_NAME_N];
    int errors = clarus_datac_errors(dc);
    uint8_t *bytes;
    size_t size = 0;
    clarus_clm e;
    int rc;

    m->dc = dc;
    m->f = f;
    m->layout = !strcmp(f->kind, "layout");
    m->name = name;
    parse(m);
    if ((m->layout || m->inline_rows) && clarus_datac_errors(dc) != errors)
        return;
    if (f->expected && !load_answers(m, f->expected))
        return;
    whole_model(m);
    if (clarus_datac_errors(dc) != errors)
        return;
    const dc_settings *settings = !strcmp(name, "timing") ? &dc->duration :
                                  !strcmp(name, "pitch") ? &dc->pitch : NULL;
    if (settings && settings->count) {
        apply_settings(m, settings);
        if (clarus_datac_errors(dc) != errors)
            return;
    }
    if (dc->accents && !strcmp(name, "pitch")) {
        apply_accents(m);
        if (clarus_datac_errors(dc) != errors)
            return;
    }
    dc_select *programs = !strcmp(name, "targets") ? dc->adjustments :
                          !strcmp(name, "timing") ? dc->timing_programs :
                          !strcmp(name, "pitch") ? dc->pitch_programs : NULL;
    if (programs) {
        for (dc_select *s = programs; s; s = s->next)
            bind_select(m, s);
        if (clarus_datac_errors(dc) != errors)
            return;
    }
    if (m->layout && !f->expected) {
        for (int i = 0; i < m->nout; i++) {
            const outdef *o = m->out + i;
            if (unbound(o))
                ERR(m, o->line, "missing rule program for %s/%s", name, o->name);
        }
        if (clarus_datac_errors(dc) != errors)
            return;
    }
    /* Partially bound test inputs keep expected rows separate from authored programs. */
    bool complete = m->layout || dc->check;
    for (int i = 0; complete && i < m->nout; i++) {
        const outdef *o = m->out + i;
        if (unbound(o))
            complete = false;
    }
    if (dc->fuse_rules && complete)
        for (int i = 0; i < m->nout; i++)
            fuse_rules(m->out[i].select);
    bytes = write_model(m, &size);
    if (clarus_datac_errors(dc) != errors)
        return;
    /* The compiled model is opened as the engine will open it, against the same lists. */
    rc = clarus_clm_open(&e, bytes, size, clarus_datac_schema, dc);
    if (rc != CLARUS_E_OK) {
        ERR(m, 0, "internal error: the compiled model is refused by its own reader (%d)", rc);
        return;
    }
    if (dc->check && programs)
        for (int i = 0; i < m->nout; i++)
            if (m->out[i].select)
                dc_select_check(dc, m->out[i].select, &e, i);
    if (dc->check && settings && settings->count)
        for (int i = 0; i < m->nout; i++)
            if (m->out[i].setting && m->out[i].setting->guard)
                dc_guard_check(dc, m->out[i].setting, &e, i);
    if (dc->check && dc->accents && !strcmp(name, "pitch")) {
        for (int i = 0; i < m->nout; i++) {
            const dc_accent *a = m->out[i].accent;
            clarus_match program;
            if (!a)
                continue;
            if (!clarus_clm_program(&e, i, a->code[1] != 0, &program))
                ERR(m, 0, "missing compiled accent program '%s'", a->name);
            else
                dc_accent_check(dc, a, &program);
        }
    }
    run_checks(m, &e);
    if (clarus_datac_errors(dc) == errors && clarus_clm_selfcheck(&e, NULL) != 0)
        ERR(m, 0, "internal error: the compiled check vectors disagree with the check lines");
    if (clarus_datac_errors(dc) != errors)
        return;
    snprintf(section, sizeof section, "model/%s", name);
    if (dc->procedural && strcmp(name, "realise") == 0 && dc_procedural_segments(dc, &e))
        return;
    remember(m, section);
    clarus_datac_emit(dc, section, bytes, size, 0, e.bound);
    if (dc->check && settings && settings->count)
        printf("%s: %d matching %s settings\n", dc->tag, settings->count, settings->items[0].file->kind);
}

/* A model's name: what its kind line says, or its file's name without the extension. */
static const char *model_name(clarus_datac *dc, const clarus_datac_file *f)
{
    char *name, *dot;

    if (f->kind_arg != NULL)
        return f->kind_arg;
    name = clarus_datac_strdup(dc, f->base);
    dot = strrchr(name, '.');
    if (dot != NULL)
        *dot = '\0';
    return name;
}

int dc_compile_models(clarus_datac *dc, clarus_datac_file *const *file, int nfile)
{
    int errors = clarus_datac_errors(dc);
    const char **name = clarus_datac_alloc(dc, (size_t)nfile * sizeof *name);

    for (int i = 0; i < nfile; i++) {
        size_t n;

        name[i] = model_name(dc, file[i]);
        n = strlen(name[i]);
        if (n < 1 || n > CLARUS_PACK_NAME_N - 1 - 6 || strspn(name[i], "abcdefghijklmnopqrstuvwxyz0123456789-") != n) {
            clarus_datac_error(dc, file[i], 0, "'%s' cannot name a model: 1 to %d of a-z, 0-9 and '-' (say "
                            "'#: kind model NAME', or name the file NAME.clm)", name[i], CLARUS_PACK_NAME_N - 1 - 6);
            continue;
        }
        for (int k = 0; k < i; k++)
            if (strcmp(name[k], name[i]) == 0) {
                clarus_datac_error(dc, file[i], 0, "model '%s' is also %s: a model is one file", name[i], file[k]->path);
                n = 0;
            }
        if (n > 0)
            one_model(dc, file[i], name[i]);
    }
    return clarus_datac_errors(dc) != errors ? -1 : 0;
}

/* ---- listing a compiled model ---------------------------------------------------------------- */

#define TABP(h, t, type) ((const type *)(const void *)((const uint8_t *)(h) + (h)->tab[t].off))

static void print_opnd(const clm_opnd *o)
{
    if (o->kind == CLM_A_CONST)
        printf(" %d", (int)o->v);
    else if (o->kind == CLM_A_ARG)
        printf(" %s$%d", o->neg ? "-" : "", (int)o->v);
    else if (o->kind == CLM_A_ACC)
        printf(" %sx", o->neg ? "-" : "");
}

/* The model as numbers, in the order of its tables: what a reader needs to see that a pack holds
   what a text said, and what `clarus-datac --dump` prints for a section "model/<name>". */
static void dump_one(const clarus_pack *p, const clarus_pk_dirent *d)
{
    static const char *const step_name[] = { "?", "scale", "add", "clamp", "select", "lookup", "dscale" };
    clarus_clm e;
    const clm_hdr *h;
    const char *str;
    const clm_out *out;
    const clm_node *node;
    const clm_table *tab;
    const int32_t *ints;

    printf("# %s\n", d->name);
    if (clarus_clm_open(&e, clarus_pack_data(p, d), d->size, NULL, NULL) != CLARUS_E_OK) {
        printf("malformed\n");
        return;
    }
    h = (const clm_hdr *)(const void *)e.blob;
    str = TABP(h, CLM_T_STR, char);
    out = TABP(h, CLM_T_OUT, clm_out);
    node = TABP(h, CLM_T_NODE, clm_node);
    tab = TABP(h, CLM_T_TABLE, clm_table);
    ints = TABP(h, CLM_T_INT, int32_t);
    printf("bound 0x%08X\n", (unsigned)h->bound);
    for (uint32_t i = 0; i < h->tab[CLM_T_USE].n; i++) {
        const clm_use *u = TABP(h, CLM_T_USE, clm_use) + i;
        const char *set = clarus_featset_name(u->set);

        printf("uses %s %s at %u %s", set != NULL ? set : "?", str + u->name, (unsigned)u->pos,
               u->kind == CLARUS_FK_INT ? "int" : "cat");
        if (u->kind == CLARUS_FK_CAT)
            printf(" %s", dc_domain_name(u->domain) != NULL ? dc_domain_name(u->domain) : "?");
        printf("\n");
    }
    for (uint32_t i = 0; i < clm_set_count(h); i++) {
        printf("set %u", (unsigned)i);
        if (clm_mask_format(h->format)) {
            static const int32_t extra[] = { -2, -1, 65533, 65534, 65535 };
            for (int32_t v = 0; v < CLM_MASK_LIMIT; v++)
                if (clm_set_member(h, i, v))
                    printf(" %d", (int)v);
            for (unsigned k = 0; k < CLARUS_COUNT(extra); k++)
                if (clm_set_member(h, i, extra[k]))
                    printf(" %d", (int)extra[k]);
        } else if (clm_is_code(h->format)) {
            const clm_set_v2 *s = TABP(h, CLM_T_SET, clm_set_v2) + i;
            const uint32_t *words = TABP(h, CLM_T_BITS, uint32_t) + s->bits;
            const uint32_t *loose = words + ((uint32_t)s->nbits + 31u) / 32u;

            for (uint32_t v = 0; v < s->nbits; v++)
                if ((words[v / 32] >> (v % 32)) & 1u)
                    printf(" %u", (unsigned)v);
            for (uint32_t k = 0; k < s->nloose; k++)
                printf(" %d", (int)(int32_t)loose[k]);
        } else {
            const clm_set *s = TABP(h, CLM_T_SET, clm_set) + i;

            for (uint32_t v = 0; v < s->nbits; v++)
                if ((TABP(h, CLM_T_BITS, uint32_t)[s->bits + v / 32] >> (v % 32)) & 1u)
                    printf(" %u", (unsigned)v);
            for (uint32_t k = 0; k < s->nloose; k++)
                printf(" %d", (int)ints[s->loose + k]);
        }
        printf("\n");
    }
    for (uint32_t i = 0; i < clm_shape_count(h); i++) {
        clarus_clm_tform forms[CLARUS_CLM_SHAPE_MAX];
        int n = clarus_clm_shape(&e, (int)i, forms);

        printf("shape %u", (unsigned)i);
        for (int k = 0; k < n; k++) {
            const clarus_clm_tform *tf = &forms[k];

            printf(" %s", clarus_clm_anchor_name(tf->a) != NULL ? clarus_clm_anchor_name(tf->a) : "?");
            if (tf->num != 0)
                printf(">%s@%d/%d", clarus_clm_anchor_name(tf->b) != NULL ? clarus_clm_anchor_name(tf->b) : "?",
                       tf->num, tf->den);
            if (tf->offset != 0)
                printf("%+d", (int)tf->offset);
        }
        printf("\n");
    }
    if (h->tab[CLM_T_RECOFF].n > 0)
        for (uint32_t i = 0; i + 1 < h->tab[CLM_T_RECOFF].n; i++) {
            uint32_t end = clm_record_offset(h, i + 1);

            printf("rec %u", (unsigned)i);
            for (uint32_t k = clm_record_offset(h, i); k < end; k++)
                printf(" %d", TABP(h, CLM_T_RECVAL, int16_t)[k]);
            printf("\n");
        }
    uint32_t yes_base = 0;      /* format 3: where the next tree's run of CLM_T_YES begins */

    for (uint32_t i = 0; i < h->tab[CLM_T_OUT].n; i++) {
        const clm_out *o = &out[i];
        const char *set = o->set != CLM_NO_SET ? clarus_featset_name(o->set) : "-";
        const char *unit = o->unit == CLM_U_MS ? "ms" : "int";

        if (o->type == CLM_O_SELECT || o->type == CLM_O_LENGTH || o->type == CLM_O_FLAG || clm_blocks(o->type)) {
            const clm_select *prog = TABP(h, CLM_T_INT, clm_select) + o->a;
            printf("%s %s %s tests %u rules %u entries %u\n",
                   o->type == CLM_O_LENGTH ? "length" : o->type == CLM_O_FLAG ? "flag" :
                   o->type == CLM_O_COUNT ? "count" : o->type == CLM_O_PLACE ? "place" :
                   o->type == CLM_O_HEIGHT ? "height" : o->type == CLM_O_BAND ? "band" :
                   o->type == CLM_O_DURATION ? "duration" : "select",
                   str + o->name, set, clm_terms(prog), clm_rule_count(prog), o->c);
        } else if (o->type == CLM_O_MATCH) {
            printf("match %s record %u bytes %u\n", str + o->name, (unsigned)o->a, (unsigned)o->b);
        } else if (o->type == CLM_O_FIXED) {
            printf("fixed %s %s %s %d\n", str + o->name, set != NULL ? set : "?", unit, (int)(int32_t)o->a);
        } else if (o->type == CLM_O_GUARD) {
            const clm_result *prog = TABP(h, CLM_T_INT, clm_result) + o->a;
            printf("guard %s %s %s yes %u no %u entries %u\n", str + o->name,
                   set ? set : "?", unit, prog->yes, prog->no, o->c);
            for (unsigned j = 0; j < prog->total; j++) {
                const clm_guard *t = clm_guards(prog) + j;
                printf("  %s %u op %u arg %d\n", j < prog->terms ? "condition" : "trace",
                       t->feat, t->op, t->op == CLM_N_IN ? (int)t->arg : (int)(int16_t)t->arg);
            }
            printf("  entries");
            for (unsigned j = 0; j < (1u << prog->total); j++)
                printf(" %u", clm_guard_entries(prog)[j]);
            printf("\n");
        } else if (clm_rows(o->type)) {
            bool packed = clm_bit_rows(h->format);
            uint32_t pos = packed ? o->a & CLM_BIT_OFFSET : o->a;
            uint32_t first = packed ? (o->b + (o->a >> 24)) / 2u : 0;
            uint32_t ordinal = o->b;
            printf("rows %s %s %s entries %u\n", str + o->name, set != NULL ? set : "?",
                   o->type == CLM_O_ROWS_REC ? "record" : unit, (unsigned)o->c);
            for (uint32_t row = 0; row < o->c; row++) {
                printf("  %u", row);
                for (;;) {
                    uint8_t op;
                    uint16_t f;
                    int32_t arg;
                    if (!clm_read_row(h, ordinal++, first + row, &pos, &op, &f, &arg))
                        return;
                    if (op == CLM_N_LEAF) {
                        printf(" -> %d\n", (int)arg);
                        break;
                    }
                    printf(" %u%s%d", (unsigned)f, op == CLM_N_IN ? "@" : op == CLM_N_LT ? "<" : "=", (int)arg);
                }
            }
        } else if (o->type == CLM_O_TREE_INT || o->type == CLM_O_TREE_REC) {
            printf("tree %s %s %s entries %u\n", str + o->name, set != NULL ? set : "?",
                   o->type == CLM_O_TREE_REC ? "record" : unit, (unsigned)o->c);
            if (clm_is_code(h->format)) {
                const uint8_t *code = TABP(h, CLM_T_NODE, uint8_t);
                const uint32_t *yes = h->format == CLARUS_CLM_FORMAT ? TABP(h, CLM_T_YES, uint32_t) + yes_base : NULL;
                uint32_t pos = o->a, end = o->a + o->b, nidx = 0, lidx = 0, test = 0;

                yes_base += o->c - 1u;

                while (pos < end) {
                    uint8_t op = 0;
                    uint16_t feat = 0;
                    int32_t arg = 0;
                    uint32_t next = 0, no_pos = 0;

                    (void)clm_v2_decode_node(code, end, pos, &op, &feat, &arg, &next, &no_pos);
                    printf("  %u: ", (unsigned)nidx);
                    if (op == CLM_N_LEAF) {
                        printf("= %d @%u\n", (int)arg, (unsigned)lidx++);
                    } else {
                        uint32_t skip_nodes = 0;

                        /* A subtree of y leaves has 2y - 1 nodes. */
                        if (yes != NULL)
                            skip_nodes = 2u * yes[test++] - 1u;
                        else if (h->format == CLARUS_CLM_FORMAT_INDEXED) {
                            const uint32_t *index = TABP(h, CLM_T_YES, uint32_t);
                            skip_nodes = 2u * (clm_rank_at(code, index, o->a, no_pos) - lidx) - 1u;
                        } else
                            clm_v2_count_subtree(code, next, no_pos, &skip_nodes, NULL);
                        printf("? %u %s %d else %u\n", (unsigned)feat,
                               op == CLM_N_IN ? "in" : op == CLM_N_LT ? "<" : "is", (int)arg,
                               (unsigned)(nidx + 1u + skip_nodes));
                    }
                    nidx++;
                    pos = next;
                }
            } else {
                for (uint32_t k = o->a; k < o->a + o->b; k++) {
                    const clm_node *n = &node[k];

                    printf("  %u: ", (unsigned)(k - o->a));
                    if (n->op == CLM_N_LEAF)
                        printf("= %d @%u\n", (int)n->arg, (unsigned)n->no);
                    else
                        printf("? %u %s %d else %u\n", (unsigned)n->feat,
                               n->op == CLM_N_IN ? "in" : n->op == CLM_N_LT ? "<" : "is", (int)n->arg,
                               (unsigned)(n->no - o->a));
                }
            }
        } else if (o->type == CLM_O_TABLE) {
            const clm_table *t = &tab[o->a];
            uint32_t ncol = t->n2 > 0 ? t->n2 : 1;

            printf("table %s %s %s", str + o->name, unit, set != NULL ? set : "?");
            if (t->f1 != CLM_NO_FEAT)
                printf(" by %u", (unsigned)t->f1);
            if (t->f2 != CLM_NO_FEAT)
                printf(" %u", (unsigned)t->f2);
            printf("\n");
            if (t->n2 > 0) {
                printf("  cols");
                for (uint32_t c = 0; c < t->n2; c++)
                    printf(" %d", (int)ints[t->k2 + c]);
                printf("\n");
            }
            for (uint32_t r = 0; r < t->n1; r++) {
                printf("  row %d", (int)ints[t->k1 + r]);
                for (uint32_t c = 0; c < ncol; c++)
                    printf(" %d", (int)ints[t->val + r * ncol + c]);
                printf("\n");
            }
        } else {
            printf("form %s %u\n", str + o->name, (unsigned)o->c);
            for (uint32_t k = o->a; k < o->a + o->b; k++) {
                const clm_step *s = TABP(h, CLM_T_STEP, clm_step) + k;

                printf("  %s", step_name[s->op <= CLM_F_DSCALE ? s->op : 0]);
                for (int j = 0; j < 4; j++) {
                    if (s->o[j].kind == CLM_A_TABLE)
                        printf(" table%d", (int)s->o[j].v);
                    else
                        print_opnd(&s->o[j]);
                }
                printf("\n");
            }
        }
    }
    if (clm_is_code(h->format)) {
        clm_vectors r;
        if (!clarus_clm_vectors_begin(h, &r))
            return;
        for (uint32_t i = 0; i < r.count; i++) {
            clm_check c;
            if (!clarus_clm_vector(h, &r, &c, NULL))
                return;
            const clm_out *o = &out[c.out];
            bool form = o->type == CLM_O_FORM;
            printf("check %s", str + o->name);
            for (uint32_t k = 0; k < c.n; k++) {
                uint32_t pos;
                int32_t value;
                if (!clm_check_arg(&r, form, k, &c.first, r.len, &pos, &value))
                    return;
                printf(" %s%u=%d", form ? "$" : "", (unsigned)pos, (int)value);
            }
            printf(" -> %d", (int)c.want);
            if (c.entry != CLM_NO_ENTRY)
                printf(" @%u", (unsigned)c.entry);
            printf("\n");
        }
    } else {
        for (uint32_t i = 0; i < h->tab[CLM_T_CHECK].n; i++) {
            const clm_check *c = TABP(h, CLM_T_CHECK, clm_check) + i;
            const clm_out *o = &out[c->out];

            printf("check %s", str + o->name);
            if (o->type == CLM_O_FORM)
                for (uint32_t k = 0; k < c->n; k++)
                    printf(" $%u=%d", (unsigned)k, (int)ints[c->first + k]);
            else
                for (uint32_t k = 0; k < c->n; k++)
                    printf(" %d=%d", (int)ints[c->first + 2 * k], (int)ints[c->first + 2 * k + 1]);
            printf(" -> %d", (int)c->want);
            if (c->entry != CLM_NO_ENTRY)
                printf(" @%u", (unsigned)c->entry);
            printf("\n");
        }
    }
}

static void dump(const clarus_pack *p, const char *arg)
{
    for (uint32_t i = 0; i < p->nsection; i++) {
        const clarus_pk_dirent *d = clarus_pack_at(p, i);

        if (strncmp(d->name, "model/", 6) != 0 || (arg != NULL && strcmp(d->name + 6, arg) != 0))
            continue;
        dump_one(p, d);
    }
}

const clarus_datac_kind clarus_datac_kind_model = { "model", CLARUS_DP_MODELS, dc_compile_models, dump };
