{ pkgs ? import <nixpkgs> {} }:

pkgs.mkShell {
  name = "notblood-wasm-devshell";

  buildInputs = with pkgs; [
    emscripten
    gnumake
    pkg-config
    python3
    dosbox
    git
    which
  ];

  shellHook = ''
    export EM_CACHE="$PWD/.emscripten_cache"
    echo "NotBlood-WASM dev environment loaded (Emscripten $(emcc --version | head -n1 | cut -d' ' -f1-4))"
  '';
}
