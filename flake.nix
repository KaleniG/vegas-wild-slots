{
  description = "Vegas Wild Slots, an Android game, on a PC with keyboard, mouse or gamepad";

  inputs.nixpkgs.url = "github:NixOS/nixpkgs/nixos-26.11";

  outputs = { self, nixpkgs }:
    let
      system = "x86_64-linux";
      pkgs = nixpkgs.legacyPackages.${system};
    in
    {
      packages.${system} = rec {
        vegas-wild-slots = pkgs.callPackage ./package.nix { };
        default = vegas-wild-slots;
      };

      overlays.default = final: _prev: {
        vegas-wild-slots = final.callPackage ./package.nix { };
      };

      # programs.vegas-wild-slots.enable = true;
      nixosModules.default = import ./nix/module.nix [ "environment" "systemPackages" ];
      homeManagerModules.default = import ./nix/module.nix [ "home" "packages" ];

      checks.${system} = {
        build = self.packages.${system}.default;
        shellcheck = pkgs.runCommand "shellcheck" { } ''
          ${pkgs.shellcheck}/bin/shellcheck ${./vegas-wild-slots} ${./make-zip} ${./android/build.sh}
          touch $out
        '';
      };
    };
}
