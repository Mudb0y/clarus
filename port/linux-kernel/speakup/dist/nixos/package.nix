# speakup_clarus for a NixOS kernel: kernelPackages.callPackage ./package.nix { src = <Clarus's
# kernel source tree>; } (zig build kernel-src, or the nightly's clarus-nightly-kernel-src.tar.gz).
# Speakup's headers come from the kernel's own source (kernel.src), which NixOS's kernel.dev does
# not keep; nothing is fetched.
{ lib, stdenv, kernel, kernelModuleMakeFlags, src, version ? "0.2" }:

stdenv.mkDerivation {
  pname = "speakup-clarus";
  version = "${version}-${kernel.version}";
  inherit src;

  nativeBuildInputs = kernel.moduleBuildDependencies;
  makeFlags = kernelModuleMakeFlags ++ [
    "-C" "${kernel.dev}/lib/modules/${kernel.modDirVersion}/build"
    "CLARUS_SELFTEST=n"
  ];

  buildPhase = ''
    runHook preBuild
    mkdir speakup-src
    tar -xf ${kernel.src} -C speakup-src --wildcards --strip-components=4 \
      '*/drivers/accessibility/speakup/*.h'
    make $makeFlags M=$PWD SPEAKUP_SRC=$PWD/speakup-src modules
    runHook postBuild
  '';

  installPhase = ''
    runHook preInstall
    install -D -m 0644 speakup_clarus.ko $out/lib/modules/${kernel.modDirVersion}/extra/speakup_clarus.ko
    runHook postInstall
  '';

  meta = {
    description = "Speakup synthesizer speaking with the Clarus engine through ALSA, from the start of boot";
    license = with lib.licenses; [ mit gpl2Only ];
    platforms = [ "x86_64-linux" "aarch64-linux" ];
  };
}
