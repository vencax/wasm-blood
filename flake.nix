{
  description = "NotBlood-WASM: Port of Blood (1997) to WebAssembly";

  inputs = {
    nixpkgs.url = "github:NixOS/nixpkgs/nixos-unstable";
    flake-utils.url = "github:numtide/flake-utils";
  };

  outputs = { self, nixpkgs, flake-utils }:
    flake-utils.lib.eachDefaultSystem (system:
      let
        pkgs = import nixpkgs { inherit system; };
      in
      {
        devShells.default = pkgs.mkShell {
          name = "notblood-wasm-devshell";

          buildInputs = with pkgs; [
            emscripten
            gnumake
            pkg-config
            python3
            dosbox
            git
            which
            sdl3
          ];

          shellHook = ''
            export EM_CACHE="$PWD/.emscripten_cache"
            echo "NotBlood-WASM dev environment loaded (Emscripten $(emcc --version | head -n1 | cut -d' ' -f1-4))"
          '';
        };
      }
    );
}
