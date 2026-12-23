# Speech regression data

These files preserve the predictions of Clarus at `2043e47`. Edit the
language's `.rules` to change speech. The library, CLI and add-ons build
without this directory. Run `zig build check-rules` to compare the
result with the recorded behavior across all languages.

* `voice.clm` contains only arithmetic, lookup tables and their checks.
  These independently verify both the shared and local voice settings.
* `realise.expected` lists disjoint sets of phone contexts. Each row gives
  the phone ID and optional hexadecimal masks for the named inputs, followed
  by the full segment record. Omitted inputs take every valid value. Bit 63
  represents the edge sentinel for categorical inputs and the last bin for
  counts. The answer includes the original flap source. The checker splits
  each set at any new guard that can change the result.
* `timing.expected`, `pitch.expected` and `targets.expected` contain
  record pools and flat lists of answers. Each list names an output and
  each line starts with the first diagnostic entry number on that line.
  The layout digest fixes the feature definitions, input partition, entry
  numbering and probe inputs independently of changes to the rules.

The answer lists came from reading the old results in diagnostic order.
The segment cases came from intersecting the original feature domains
and resolving both outputs for each nonempty intersection. No baseline
checkout or regeneration step is needed. The checker compares the
compiled rules with the expected values, then compares the verified
sections byte for byte with those in the actual build.

For focused tests, pass a layout and its answer sheet to `clarus-datac`
along with just the rules being edited. The compiler marks any remaining
outputs supplied by test answers so `--audit-rules` rejects that pack.
Supplying a layout alone requires complete rule coverage.
