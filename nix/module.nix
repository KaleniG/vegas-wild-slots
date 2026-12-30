# The same module for NixOS and Home Manager; they only differ in where packages go.
packagesPath:
{ config, lib, pkgs, ... }:

let
  cfg = config.programs.vegas-wild-slots;
in
{
  options.programs.vegas-wild-slots = {
    enable = lib.mkEnableOption "Vegas Wild Slots, an Android game, in a small Android machine. The game itself is installed afterwards, with `vegas-wild-slots install`";

    gameFolder = lib.mkOption {
      type = lib.types.nullOr lib.types.str;
      default = null;
      example = "$HOME/Games/VegasWildSlots";
      description = "The folder the game and its progress are kept in. null means ~/.local/share/vegas-wild-slots.";
    };

    package = lib.mkOption {
      type = lib.types.package;
      default = pkgs.callPackage ../package.nix { inherit (cfg) gameFolder; };
      defaultText = lib.literalExpression "pkgs.callPackage ./package.nix { inherit (config.programs.vegas-wild-slots) gameFolder; }";
      description = "The package with the launcher, the app menu entry and the icon.";
    };
  };

  config = lib.mkIf cfg.enable (lib.setAttrByPath packagesPath [ cfg.package ]);
}
