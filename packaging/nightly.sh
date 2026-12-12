#!/bin/sh
# nightly.sh version
# nightly.sh assets OUT_DIR VERSION
#
# The two steps of a nightly build (.github/workflows/nightly.yml) that are not make targets, so
# that they can be run and read outside GitHub too. Run from the top of the checkout.
#
# `version` prints the version of a nightly of the checked-out commit: the library's version
# (CLARUS_VERSION_* in include/clarus.h) and the commit's date in UTC as a fourth number,
# 1.0.0.20261212. It orders a nightly after the release it is built on and before the next one,
# and it is all numbers and dots, as NVDA wants of an add-on's version (NVDA_ADDON_VERSION).
#
# `assets` gathers the packages of a release build of that commit (make check-nvda
# NVDA_ADDON_VERSION=VERSION, make check-linux-dist) under the names the nightly release gives
# them, in OUT_DIR/assets/ with SHA256SUMS, and writes the release's text to OUT_DIR/notes.md.
# The names have no version in them, so a link to one stays good from one nightly to the next.
set -eu
lib_version() {
    awk '/^.define CLARUS_VERSION_(MAJOR|MINOR|PATCH) /{printf "%s%s", s, $3; s="."}' include/clarus.h
}
case ${1:-} in
version)
    echo "$(lib_version).$(TZ=UTC0 git show -s --format=%cd --date=format-local:%Y%m%d HEAD)"
    ;;
assets)
    out=${2:?usage: nightly.sh assets OUT_DIR VERSION}
    version=${3:?usage: nightly.sh assets OUT_DIR VERSION}
    a=$out/assets
    rm -rf "$out"
    mkdir -p "$a"
    cp "build/release-nvda/clarus-$version.nvda-addon" "$a/clarus-nightly.nvda-addon"
    for t in x86:mingw32 x64:mingw64 arm64:mingwarm64; do
        cp "build/release-${t#*:}/clarus-${t#*:}.zip" "$a/clarus-nightly-windows-${t%%:*}.zip"
    done
    for arch in x86_64 aarch64; do
        cp "build/release-linux-$arch/clarus-linux-$arch.tar.gz" "$a/clarus-nightly-linux-$arch.tar.gz"
    done
    (cd "$a" && sha256sum -- * > SHA256SUMS)
    commit=$(git rev-parse HEAD)
    when=$(TZ=UTC0 git show -s --format=%cd --date=format-local:'%Y-%m-%d %H:%M UTC' HEAD)
    server=${GITHUB_SERVER_URL:-https://github.com}
    repo=${GITHUB_REPOSITORY:-Mudb0y/clarus}
    {
        echo "Clarus $version, built from [\`$(echo "$commit" | cut -c1-12)\`]($server/$repo/commit/$commit) of $when."
        echo
        printf '%s %s %s\n' "A nightly is published only when all of these pass: \`make check\` on Linux;" \
            "the Windows libraries' tests under Wine; the NVDA add-on's driver under Wine in 32-bit and 64-bit Windows Python;" \
            "and the ARM64 code and both Linux packages (program, Speech Dispatcher module and installer), run under qemu or through a standard glibc loader, sample for sample against the Linux build. Nobody has tried it by hand."
        echo
        echo "| File | What it is |"
        echo "|---|---|"
        echo "| \`clarus-nightly.nvda-addon\` | The NVDA add-on, for NVDA 2024.1 and later on 32-bit, 64-bit and ARM64 Windows |"
        echo "| \`clarus-nightly-windows-x64.zip\`, \`-x86.zip\`, \`-arm64.zip\` | \`clarus.dll\` with its header and import library, and \`clarus.exe\` |"
        echo "| \`clarus-nightly-linux-x86_64.tar.gz\`, \`-aarch64.tar.gz\` | \`libclarus.so.1\` with its header and a pkg-config file, \`clarus\`, and the Speech Dispatcher module \`sd_clarus\`, for glibc 2.28 or later; \`sudo clarus/install.sh\` installs them |"
        echo "| \`SHA256SUMS\` | The files' SHA-256 sums |"
        if [ -n "${GITHUB_RUN_ID:-}" ]; then
            echo
            echo "Built by [run $GITHUB_RUN_ID]($server/$repo/actions/runs/$GITHUB_RUN_ID)."
        fi
    } > "$out/notes.md"
    echo "nightly: $(ls "$a" | wc -l) files in $a, notes in $out/notes.md"
    ;;
*)
    echo "usage: nightly.sh version | nightly.sh assets OUT_DIR VERSION" >&2
    exit 2
    ;;
esac
