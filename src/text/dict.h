/*
 * text/dict.h -- dictionary sets: the caller's pronunciation dictionaries.
 *
 * A dictionary set belongs to one language for life and holds independent volumes mapping keys
 * (up to 128 bytes) to translations (up to 512 bytes) plus tab-separated load/save file support.
 * Word-level lookup order and translation expansion live in text/front.h.
 *
 * Thread-safe and reference-counted: the caller thread edits while the engine worker reads,
 * copying translations out under the internal mutex.
 *
 * Encoding: caller dictionaries store raw bytes in the language's ECI encoding (Windows-1252, or
 * UTF-8 for Polish), converting at the engine dictionary boundary (clarus_lang_env.dict via
 * text/input.h clarus_recode_out/in). Carried dictionaries (clarus_cdict_get) are compiled directly
 * into packs in the language's internal alphabet.
 *
 * Dictionary sets track their language's encoding so truncation respects UTF-8 character
 * boundaries and dictionary file loading validates decoded characters against CLARUS_CHF_DICT_OK.
 *
 * Return codes map directly to public ECIDictError values (volume validity is checked before
 * validating key/translation strings).
 *
 * Layer 4.
 */
#ifndef CLARUS_DICT_H
#define CLARUS_DICT_H

#include "base/arena.h"
#include "base/base.h"
#include "lang/langdata.h"

enum { CLARUS_DICT_MAIN = 0, CLARUS_DICT_ROOT = 1, CLARUS_DICT_ABBV = 2, CLARUS_DICT_EXT = 3, CLARUS_DICT_VOLUMES = 4 };
enum { CLARUS_DICT_KEY_MAX = 128, CLARUS_DICT_TR_MAX = 512, CLARUS_DICT_MATCH_MAX = 79 };

/* Dictionary status codes matching ECIDictError. */
enum {
    CLARUS_DICT_OK = 0, CLARUS_DICT_NOMEM = 2, CLARUS_DICT_INTERNAL = 3, CLARUS_DICT_NO_ENTRY = 4,
    CLARUS_DICT_ACCESS = 6, CLARUS_DICT_BAD_VOLUME = 7
};

typedef struct clarus_dictset clarus_dictset;

/* A new empty set for `language` (a language word with the code-set byte cleared), with one
   reference. NULL on allocation failure. Its encoding is the one the language's own data states
   (clarus_pk_lang.encoding in the pack the build's registry holds for the language); a language the
   build does not have, or whose pack does not say, is taken to be one byte a character. */
clarus_dictset *clarus_dictset_new(uint32_t language);

/* The same, for a caller that holds the fact itself (a tool, a test, a pack handed over from a
   file): `encoding` is an clarus_encoding (pack/schema.h). */
clarus_dictset *clarus_dictset_new_enc(uint32_t language, int encoding);

void         clarus_dictset_retain(clarus_dictset *d);
void         clarus_dictset_release(clarus_dictset *d);      /* frees at the last release; NULL allowed */
uint32_t     clarus_dictset_language(const clarus_dictset *d);
int          clarus_dictset_encoding(const clarus_dictset *d);

/*
 * Adds the entry or replaces the entry with that exact key (byte for byte, case-sensitive). A NULL
 * translation deletes the entry and succeeds whether or not it existed. An empty key or an empty
 * translation is CLARUS_DICT_ACCESS and changes nothing. A longer key or translation is cut to the
 * limit (for a UTF-8 language at the last whole character within it), also when the entry is
 * being deleted. No other check is made on either string. `volumes` is the bit mask of volumes
 * the volume's language has (clarus_pk_lang.dict_volumes): an unsupported volume in 0..3 returns
 * CLARUS_DICT_BAD_VOLUME, a number outside 0..3 returns CLARUS_DICT_ACCESS, and either check happens
 * before inspecting the strings. CLARUS_DICT_NOMEM leaves the volume unchanged.
 */
int clarus_dictset_update(clarus_dictset *d, int volume, unsigned volumes,
                    const uint8_t *key, size_t kn, const uint8_t *tr, size_t tn);

/* Looks the exact key up and, on a hit, appends the translation to *out. The key is not cut: one
   longer than the limit is in no volume. CLARUS_DICT_OK, CLARUS_DICT_NO_ENTRY (also for an empty key),
   CLARUS_DICT_BAD_VOLUME, CLARUS_DICT_ACCESS or CLARUS_DICT_NOMEM. */
int clarus_dictset_get(clarus_dictset *d, int volume, unsigned volumes,
                 const uint8_t *key, size_t kn, clarus_buf *out);

/* Walks a volume: *cursor is 0 to begin; each call appends one entry's key and translation to the
   two buffers and advances the cursor; CLARUS_DICT_NO_ENTRY when there are no more (and at once for
   an empty volume). Every entry present throughout the walk appears exactly once, whatever is
   added, replaced or deleted meanwhile, on this thread or on another; an entry added during the
   walk appears later in it. The order is otherwise unspecified (it is the order in which the keys
   first came into the volume, which a save and a load keep). When a call fails neither buffer
   has grown and the cursor has not moved. */
int clarus_dictset_walk(clarus_dictset *d, int volume, unsigned volumes,
                  uint32_t *cursor, clarus_buf *key, clarus_buf *tr);

/* How many entries the volume holds; 0 for a volume number outside 0..3. */
size_t clarus_dictset_count(clarus_dictset *d, int volume);

/*
 * Load a tab-separated dictionary file into `volume`: key, tab, translation per line, trimming
 * whitespace around keys/translations and dropping lines with missing tabs or disallowed characters
 * (CLARUS_CHF_DICT_OK; decoded UTF-8 characters are checked for UTF-8 languages). Lines > 703 bytes
 * split cleanly into 703-byte records (text/dict_format.h); trailing lines without LF and leading
 * UTF-8 BOM are accepted; NUL bytes truncate only the remainder of that line.
 *
 * Merges into existing entries (replacing duplicate keys) atomically after parsing the entire
 * file. Bare filenames without path separators fall back to searching $PATH directories.
 *
 * Returns CLARUS_DICT_OK, CLARUS_DICT_ACCESS (I/O failure, directory path, invalid/unsupported volume),
 * or CLARUS_DICT_NOMEM. charset may be NULL to skip character filtering.
 */
int clarus_dictset_load(clarus_dictset *d, int volume, unsigned volumes,
                  const char *path, const clarus_pk_char *charset);

/* Writes a volume, one line per entry, key, tab, translation, line feed (CR LF on Windows), in
   walk order; an empty file for an empty volume. What was loaded from a file loads back from the
   file this writes as the same entries in the same order. CLARUS_DICT_OK; CLARUS_DICT_ACCESS (the file
   cannot be created or written; a volume the language does not have or a number outside 0..3);
   CLARUS_DICT_NOMEM. */
int clarus_dictset_save(clarus_dictset *d, int volume, unsigned volumes, const char *path);

/* The carried dictionary: a read-only view of a pack's "dict/<volume>" section (its layout is in
   text/dict_format.h), looked up by the same rule. Returns 1 and appends the translation on a
   hit, 0 on a miss or when the language carries none; CLARUS_E_NOMEM if the translation could not
   be appended; CLARUS_E_DATA if the section is not one this library reads (another layout, or bytes
   that are no section: a lookup never reads outside the section, whatever it holds). */
int clarus_cdict_get(const clarus_langdata *L, int volume, const uint8_t *key, size_t kn, clarus_buf *out);

/* Checks every carried volume of a pack in full: each entry inside its section, the keys in order
   and none twice. 0, or CLARUS_E_DATA. A pack is checked like this once, when it is compiled; this
   is for tools and tests, and for a pack that comes from a file. */
int clarus_cdict_check(const clarus_langdata *L);

/* How many entries the language carries in a volume; 0 if none, or if the section cannot be read. */
uint32_t clarus_cdict_count(const clarus_langdata *L, int volume);

#endif /* CLARUS_DICT_H */
