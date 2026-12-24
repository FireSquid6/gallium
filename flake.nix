{
  description = "Gallium Linux desktop and server release";
  inputs.nixpkgs.url = "github:NixOS/nixpkgs/nixos-unstable";

  outputs = { self, nixpkgs }:
    let
      system = "x86_64-linux";
      pkgs = nixpkgs.legacyPackages.${system};
      release = builtins.fromJSON (builtins.readFile ./release.json);
    in {
      devShells.${system}.default = pkgs.mkShell {
        packages = with pkgs; [ actionlint shellcheck jq gnutar gzip ];
      };
      # The companion flake is assembled after the Linux archive is hashed.
      packages.${system} = pkgs.lib.optionalAttrs (builtins.pathExists ./release.json) {
        default = self.packages.${system}.gallium;
        gallium = pkgs.stdenvNoCC.mkDerivation {
          pname = "gallium";
          inherit (release) version;
          src = pkgs.fetchurl { inherit (release) url sha256; };
          nativeBuildInputs = with pkgs; [ autoPatchelfHook makeWrapper ];
          buildInputs = with pkgs; [
            alsa-lib at-spi2-core cairo dbus expat glib libgbm libx11 libxcb
            libxcomposite libxdamage libxext libxfixes libxkbcommon libxrandr
            nspr nss pango stdenv.cc.cc.lib systemd
          ];
          runtimeDependencies = with pkgs; [ gtk3 wayland libGL vulkan-loader ];
          dontStrip = true;
          installPhase = ''
            mkdir -p "$out/libexec/gallium" "$out/bin"
            cp -r . "$out/libexec/gallium/"
            makeWrapper "$out/libexec/gallium/gallium" "$out/bin/gallium" \
              --prefix PATH : ${pkgs.lib.makeBinPath [ pkgs.coreutils pkgs.openssh pkgs.systemd ]} \
              --prefix XDG_DATA_DIRS : ${pkgs.xkeyboard_config}/share \
              --set-default XKB_CONFIG_ROOT ${pkgs.xkeyboard_config}/share/X11/xkb
          '';
          meta.mainProgram = "gallium";
        };
      };
    };
}
