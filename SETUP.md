# セットアップ & リポジトリ名変更ガイド

## リポジトリ名を motion_force_analyzer に変更する(既存 squat_viewer から)

既に GitHub に squat_viewer として上げている場合:

```bat
:: 1. GitHub 側のリポジトリ名を変更
cd C:\Users\r04i28\Documents\squat_viewer
gh repo rename motion_force_analyzer

:: 2. ローカルフォルダ名も変更 (任意だが推奨)
cd ..
ren squat_viewer motion_force_analyzer
cd motion_force_analyzer

:: 3. リモートURLは gh rename で自動更新されるが、念のため確認
git remote -v
```

まだ GitHub に上げていない場合は、フォルダ名を motion_force_analyzer にしてから:

```bat
cd C:\Users\r04i28\Documents\motion_force_analyzer
git init
git add .
git commit -m "Initial commit: motion force analyzer"
gh repo create motion_force_analyzer --private --source=. --remote=origin --push
```

## ソース一式の差し替え

このリポジトリの中身で既存ファイルを上書きする。
特に以下は名称変更・機能追加が入っているため必ず差し替える:
- CMakeLists.txt (プロジェクト名 MotionForceAnalyzer)
- src/main.cpp (ウィンドウ名変更, RigidBody対応)
- src/NatNetSource.h/.cpp (RigidBody対応)
- CLAUDE.md / README.md (位置づけを心肺蘇生メインに修正)

差し替え後、CMake の再構成が必要:
- Visual Studio: プロジェクト → キャッシュの削除と再構成
- out/ フォルダを消して開き直してもよい

## Claude Code の起動

```bat
cd C:\Users\r04i28\Documents\motion_force_analyzer
claude
```

起動すると CLAUDE.md を自動で読み込み、プロジェクトの文脈を理解する。
最初に「このプロジェクトの現状を要約して」と聞くと、把握できているか確認できる。

## プロキシ(学校ネットワーク)

```bat
npm config set proxy http://http-p.srv.cc.suzuka-ct.ac.jp:8080
npm config set https-proxy http://http-p.srv.cc.suzuka-ct.ac.jp:8080
git config --global http.proxy http://http-p.srv.cc.suzuka-ct.ac.jp:8080
git config --global https.proxy http://http-p.srv.cc.suzuka-ct.ac.jp:8080
```

npm は PowerShell だと実行ポリシーでブロックされることがある。
その場合は cmd を使うか、`Set-ExecutionPolicy -Scope CurrentUser RemoteSigned`。
