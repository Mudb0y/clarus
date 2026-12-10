{
  description = "Clarus formant text-to-speech engine";

  inputs.nixpkgs.url = "https://releases.nixos.org/nixpkgs/nixpkgs-26.11pre1053303.6b5e5b7a6631/nixexprs.tar.xz";

  outputs = { self, nixpkgs }:
    let
      # The Apple systems build with the stdenv's clang (mk/host-darwin.mk); Speech Dispatcher and
      # the Windows cross shell are for Linux only.
      systems = [ "x86_64-linux" "aarch64-linux" "aarch64-darwin" ];
      forAll = f: nixpkgs.lib.genAttrs systems (system: f nixpkgs.legacyPackages.${system});
    in {
      devShells = forAll (pkgs: let
        linux = pkgs.stdenv.hostPlatform.isLinux;
        base = pkgs.lib.optionals linux [ pkgs.gcc ] ++ [
            pkgs.gnumake
            pkgs.coreutils
            pkgs.pkg-config
            pkgs.sox
            pkgs.git          # tools/dev/check-*.sh ask git what is tracked
        ];
      in pkgs.lib.optionalAttrs linux {
        # `nix develop .#windows`: the default shell and the mingw-w64 cross compilers for
        # TARGET=mingw64 and TARGET=mingw32 (mk/target-*.mk, port/), and a wow64 Wine that runs
        # both kinds of program, from the binary cache.
        windows = pkgs.mkShell {
          hardeningDisable = [ "fortify" "fortify3" "strictoverflow" ];
          packages = base ++ [
            pkgs.pkgsCross.mingwW64.buildPackages.gcc
            pkgs.pkgsCross.mingw32.buildPackages.gcc
            pkgs.wineWow64Packages.minimal
          ];
          # <pthread.h> and the library for the interface tests of tests/api, which are POSIX
          # programs and are built for Windows against winpthreads. The engine itself uses neither.
          CLARUS_WINPTHREADS64 = "${pkgs.pkgsCross.mingwW64.windows.pthreads}";
          CLARUS_WINPTHREADS32 = "${pkgs.pkgsCross.mingw32.windows.pthreads}";
          # Each compiler wrapper puts its own name into CC, AR, ... and the last one wins; the
          # Makefile names the cross tools itself (mk/target-mingw-common.mk), so every plain
          # command here is the host's again.
          shellHook = ''
            export CC=gcc CXX=g++ LD=ld AR=ar AS=as NM=nm OBJCOPY=objcopy OBJDUMP=objdump \
                   RANLIB=ranlib READELF=readelf SIZE=size STRINGS=strings STRIP=strip
          '';
        };
      } // {
        default = pkgs.mkShell {
          # The compiler wrapper's hardening would hide two things the build has to see.
          # "strictoverflow" adds -fno-strict-overflow, which makes signed overflow wrap, so the
          # sanitiser would never report a missing clarus_add32w; "fortify" defines _FORTIFY_SOURCE,
          # which warns in every file of an -O0 build (CONFIG=debug, CONFIG=cov).
          hardeningDisable = [ "fortify" "fortify3" "strictoverflow" ];
          # Speech Dispatcher's installed module library and headers (what speechd/ links against; none of
          # it is copied into the tree) and the glib its pkg-config file names. Without them `make check`
          # skips speechd/'s tests.
          buildInputs = pkgs.lib.optionals linux [ pkgs.speechd pkgs.glib.dev ];
          packages = base;
        };
      });
    };
}
