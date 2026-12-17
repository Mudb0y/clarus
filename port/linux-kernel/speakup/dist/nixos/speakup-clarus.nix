# NixOS module: speech from the start of boot, with Speakup and speakup_clarus.
#
#   imports = [ ./speakup-clarus.nix ];
#   services.speakupClarus = { enable = true; source = ./clarus-kernel-src; };
#
# speakup_clarus and the sound drivers named are loaded in the initrd, so that the initrd, its
# emergency shell and a panic are spoken; once the system starts its logins the sound card is
# handed over to userspace (PipeWire, PulseAudio, a screen reader of its own).
{ config, lib, pkgs, ... }:

let
  cfg = config.services.speakupClarus;
  module = config.boot.kernelPackages.callPackage ./package.nix { src = cfg.source; };
in
{
  options.services.speakupClarus = {
    enable = lib.mkEnableOption "speech from the start of boot with Speakup and Clarus";

    source = lib.mkOption {
      type = lib.types.path;
      description = "Clarus's kernel source tree (zig build kernel-src, or the nightly's clarus-nightly-kernel-src.tar.gz unpacked).";
    };

    soundModules = lib.mkOption {
      type = with lib.types; listOf str;
      default = [ "snd_hda_intel" "snd_hda_codec_generic" "snd_hda_codec_realtek" "snd_hda_codec_hdmi" ];
      description = "The sound drivers to load in the initrd: the machine's card and its codecs.";
    };

    language = lib.mkOption {
      type = with lib.types; nullOr str;
      default = null;
      description = "The language to speak (a BCP 47 tag); null for speech.efi's, else en-US.";
    };

    handover = lib.mkOption {
      type = lib.types.bool;
      default = true;
      description = "Hand the sound card over to userspace once the system starts its logins.";
    };
  };

  config = lib.mkIf cfg.enable {
    boot.extraModulePackages = [ module ];
    boot.initrd.kernelModules = [ "speakup" "speakup_clarus" ] ++ cfg.soundModules;
    boot.extraModprobeConfig = lib.optionalString (cfg.language != null)
      "options speakup_clarus language=${cfg.language}";

    systemd.services.speakup-clarus-handover = lib.mkIf cfg.handover {
      description = "Hand the sound card over from speakup_clarus to userspace";
      unitConfig = {
        DefaultDependencies = false;
        ConditionPathExists = "/sys/module/speakup_clarus/parameters/handover";
      };
      after = [ "basic.target" ];
      before = [ "getty-pre.target" "display-manager.service" "systemd-user-sessions.service" ];
      wantedBy = [ "multi-user.target" ];
      serviceConfig = {
        Type = "oneshot";
        RemainAfterExit = true;
        ExecStart = "${pkgs.runtimeShell} -c 'echo 1 > /sys/module/speakup_clarus/parameters/handover'";
      };
    };
  };
}
