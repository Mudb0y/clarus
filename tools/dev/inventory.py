"""Read the category and sound names shared by Clarus inspection tools."""

# Shared enums in src/pack/schema.h, src/utt/utt.h and src/model/feat.h.
CATEGORIES = {
    "class": "none vowel diphthong glide liquid nasal fricative affricate stop flap glottal syllabic pause".split(),
    "place": "none labial labiodental dental alveolar postalveolar retroflex palatal velar uvular glottal".split(),
    "pos": ["only", "first", "middle", "last"],
    "stress": ["unstressed", "primary", "secondary", "Mandarin stress level 3"],
    "onset": ["none", "h", "glottal", "hh"],
    "bool": ["false", "true"],
    "pause": ["none", "boundary", "annotation", "voice change"],
    "juncture": ["none", "syllable", "word", "phrase", "pause", "edge"],
    "carry": ["before the nuclear syllable or reset", "on the nuclear syllable",
              "one syllable past the nuclear syllable", "at least two syllables past the nuclear syllable"],
}


def rows(path):
    # The free-text examples in codes.tsv can use a locale-specific encoding.
    for line in path.read_bytes().splitlines():
        if line.strip() and not line.startswith(b"#"):
            yield [part.decode("ascii") for part in line.split(b"\t", 3)[:3]]
