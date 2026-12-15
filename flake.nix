{
  description = "Clarus formant text-to-speech engine";

  inputs.nixpkgs.url = "https://releases.nixos.org/nixpkgs/nixpkgs-26.11pre1053303.6b5e5b7a6631/nixexprs.tar.xz";

  outputs = { self, nixpkgs }:
    let
      systems = [ "x86_64-linux" "aarch64-linux" ];
      forAll = f: nixpkgs.lib.genAttrs systems (system: f nixpkgs.legacyPackages.${system});
    in {
      devShells = forAll (pkgs: let
        base = [
            pkgs.gcc
            pkgs.gnumake
            pkgs.coreutils
            pkgs.pkg-config
            pkgs.sox
            pkgs.git          # tools/dev/check-*.sh ask git what is tracked
            pkgs.python3      # port/win32/pecheck.py, tests/nvda/
        ];
      in {
        # `nix develop .#windows`, the shell for the release packages: the default shell and the
        # mingw-w64 cross compilers for TARGET=mingw64 and TARGET=mingw32 (mk/target-*.mk, port/),
        # zig for TARGET=mingwarm64 (mingw-w64's GCC has no ARM64 Windows target) and for the
        # Linux packages (`make dist-linux`), zip for the packages, a wow64 Wine that runs both x86
        # kinds of program, and qemu for ARM64 code, from the binary cache.
        windows = pkgs.mkShell {
          hardeningDisable = [ "fortify" "fortify3" "strictoverflow" ];
          packages = base ++ [
            pkgs.pkgsCross.mingwW64.buildPackages.gcc
            pkgs.pkgsCross.mingw32.buildPackages.gcc
            pkgs.zig
            pkgs.zip
            pkgs.qemu-user    # make check-arm64, make check-linux-dist
            pkgs.wineWow64Packages.minimal
          ];
          # <pthread.h> and the library for the interface tests of tests/api (and tests/eci), POSIX
          # programs built for Windows against winpthreads. The engine itself uses neither.
          CLARUS_WINPTHREADS64 = "${pkgs.pkgsCross.mingwW64.windows.pthreads}";
          CLARUS_WINPTHREADS32 = "${pkgs.pkgsCross.mingw32.windows.pthreads}";
          # Python for Windows (python.org's embeddable builds) to run the NVDA add-on's driver under
          # Wine (`make check-nvda`): 3.11 32-bit as in NVDA up to 2025, 3.13 64-bit as in NVDA 2026.
          CLARUS_WINPYTHON32 = pkgs.fetchzip {
            url = "https://www.python.org/ftp/python/3.11.9/python-3.11.9-embed-win32.zip";
            hash = "sha256-ZsHehqiRcaym735av8AqWw8kbpiekAJTUN1axV+VFpE=";
            stripRoot = false;
          };
          CLARUS_WINPYTHON64 = pkgs.fetchzip {
            url = "https://www.python.org/ftp/python/3.13.1/python-3.13.1-embed-amd64.zip";
            hash = "sha256-XTRxDFV41KC44qYD/JmvaBq9AdoGwzHtHWto6WKyOqI=";
            stripRoot = false;
          };
          # A glibc of each architecture of the Linux packages, whose loader runs them as they run
          # outside this shell (`make check-linux-dist`, packaging/linux-run.sh); the cache has both.
          CLARUS_GLIBC_X86_64 = "${nixpkgs.legacyPackages.x86_64-linux.glibc}";
          CLARUS_GLIBC_AARCH64 = "${nixpkgs.legacyPackages.aarch64-linux.glibc}";
          # Speech Dispatcher's module library and headers of each architecture, which the Linux
          # packages' sd_clarus is linked against and run with (`make dist-linux`); speechd-minimal
          # has them without the rest of Speech Dispatcher's dependencies.
          CLARUS_SPEECHD_X86_64 = "${nixpkgs.legacyPackages.x86_64-linux.speechd-minimal}";
          CLARUS_SPEECHD_AARCH64 = "${nixpkgs.legacyPackages.aarch64-linux.speechd-minimal}";
          # Each compiler wrapper puts its own name into CC, AR, ... and the last one wins; the
          # Makefile names the cross tools itself (mk/target-mingw-common.mk), so every plain
          # command here is the host's again.
          shellHook = ''
            export CC=gcc CXX=g++ LD=ld AR=ar AS=as NM=nm OBJCOPY=objcopy OBJDUMP=objdump \
                   RANLIB=ranlib READELF=readelf SIZE=size STRINGS=strings STRIP=strip
          '';
        };
        default = pkgs.mkShell {
          # The compiler wrapper's hardening would hide two things the build has to see.
          # "strictoverflow" adds -fno-strict-overflow, which makes signed overflow wrap, so the
          # sanitiser would never report a missing clarus_add32w; "fortify" defines _FORTIFY_SOURCE,
          # which warns in every file of an -O0 build (CONFIG=debug, CONFIG=cov).
          hardeningDisable = [ "fortify" "fortify3" "strictoverflow" ];
          # Speech Dispatcher's installed module library and headers (what speechd/ links against; none of
          # it is copied into the tree) and the glib its pkg-config file names. Without them `make check`
          # skips speechd/'s tests.
          buildInputs = [ pkgs.speechd pkgs.glib.dev ];
          packages = base;
        };
      });
    };
}
