{
  description = "Safe Exam Browser Linux 0.6.0 for NixOS";
  inputs.nixpkgs.url = "github:NixOS/nixpkgs/5880666fd9eb563038431edb35c2d0aa595884e6";
  outputs = { self, nixpkgs }: let
    system = "x86_64-linux";
    pkgs = import nixpkgs { inherit system; };
    seb = pkgs.stdenv.mkDerivation {
      pname = "safe-exam-browser";
      version = "0.6.0";
      src = pkgs.lib.cleanSourceWith {
        src = ./.;
        filter = path: type: !(builtins.elem (baseNameOf path) [ ".git" "result" "flake.nix" "flake.lock" "build" ]);
      };
      nativeBuildInputs = [ pkgs.qt6.qmake pkgs.qt6.wrapQtAppsHook pkgs.pkg-config ];
      buildInputs = [ pkgs.qt6.qtbase pkgs.qt6.qtwebengine pkgs.openssl pkgs.zlib ];
      qmakeFlags = [ "CONFIG+=force_qtwebengine" "CONFIG+=release" ];
      # Keep release-mode security checks; fix queries for an option absent in release builds.
      # Relaunch the wrapped Nix executable so Qt plugins remain available after pkexec.
      postPatch = ''
        substituteInPlace src/main.cpp \
          --replace-fail 'parser.isSet("dev-bypass")' 'false' \
          --replace-fail 'child.setProgram(QStringLiteral("pkexec"));' 'child.setProgram(QStringLiteral("/run/wrappers/bin/pkexec"));' \
          --replace-fail 'pkexecArgs << QCoreApplication::applicationFilePath();' 'pkexecArgs << QStringLiteral("${placeholder "out"}/bin/safe-exam-browser");'
      '';
      installPhase = ''
        runHook preInstall
        install -Dm755 bin/safe-exam-browser $out/bin/safe-exam-browser
        install -Dm644 packaging/linux/safe-exam-browser.desktop $out/share/applications/safe-exam-browser.desktop
        install -Dm644 assets/icons/safe-exam-browser.png $out/share/icons/hicolor/256x256/apps/safe-exam-browser.png
        runHook postInstall
      '';
      meta.mainProgram = "safe-exam-browser";
    };
  in {
    packages.${system}.default = seb;
    apps.${system}.default = {
      type = "app";
      meta.description = "Safe Exam Browser Linux";
      program = "${seb}/bin/safe-exam-browser";
    };
  };
}
