/* lang/catalog.h -- the checked voice listings of this build.
   tools/catalog.c probes the generated registry and its exact embedded
   packs on the build host. The target still opens and checks the chosen
   pack when an engine or dictionary needs it. */
#ifndef CLARUS_LANG_CATALOG_H
#define CLARUS_LANG_CATALOG_H

#include "pack/schema.h"

enum { CLARUS_CATALOG_VOICES = 8 };

/* In registry order. Each nonempty row has eight one-based indices into
   the shared voice table. An empty row is a registered language without
   a working reader or a complete set of models. */
extern const uint16_t clarus_catalog[][CLARUS_CATALOG_VOICES];
extern const clarus_pk_voice clarus_catalog_voices[];

#endif
