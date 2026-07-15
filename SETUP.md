# セットアップ & Git/GitHub/Claude Code 移行ガイド

このプロジェクトを Git 管理下に置き、GitHub(private)に上げ、
Claude Code で開発できるようにする手順。

前提: git / node / gh / claude はインストール済み、GitHub アカウントあり。

---

## 0. プロキシ設定(学校ネットワークの場合)

各ツールがプロキシ経由で通信できるよう設定する。
(自宅など直接接続なら不要)

```bat
:: npm
npm config set proxy http://http-p.srv.cc.suzuka-ct.ac.jp:8080
npm config set https-proxy http://http-p.srv.cc.suzuka-ct.ac.jp:8080

:: git (未設定なら)
git config --global http.proxy http://http-p.srv.cc.suzuka-ct.ac.jp:8080
git config --global https.proxy http://http-p.srv.cc.suzuka-ct.ac.jp:8080

:: gh / claude はこの環境変数を参照する (このウィンドウ内で有効)
set HTTPS_PROXY=http://http-p.srv.cc.suzuka-ct.ac.jp:8080
set HTTP_PROXY=http://http-p.srv.cc.suzuka-ct.ac.jp:8080
```

---

## 1. ソース一式を配置

このリポジトリの中身を丸ごと
`C:\Users\r04i28\Documents\squat_viewer\` に置く。

構成:
```
squat_viewer/
├ .gitignore
├ CMakeLists.txt
├ README.md
├ SETUP.md            (このファイル)
├ arduino/
│  └ arduino_force_plate_read.ino
└ src/
   ├ main.cpp
   ├ DataBus.h / .cpp
   ├ NatNetSource.h / .cpp
   ├ SerialSource.h / .cpp
   ├ Recorder.h / .cpp
   └ Player.h / .cpp
```

---

## 2. Git リポジトリ初期化

コマンドプロンプトで:

```bat
cd C:\Users\r04i28\Documents\squat_viewer

:: 初期化
git init

:: 名前とメールを未設定なら (初回のみ)
git config --global user.name "Your Name"
git config --global user.email "you@example.com"

:: 全ファイルをステージ (.gitignore で成果物は除外される)
git add .

:: 何が入るか確認 (out/ build/ .vs/ *.dll が含まれていなければOK)
git status

:: 初回コミット
git commit -m "Initial commit: squat analyzer viewer"
```

---

## 3. GitHub CLI で認証

まだ gh にログインしていなければ:

```bat
gh auth login
```

対話式に聞かれる:
- What account? → **GitHub.com**
- Protocol? → **HTTPS**
- Authenticate? → **Login with a web browser**(ブラウザで認証)
  または **Paste an authentication token**

---

## 4. private リポジトリを作成して push

```bat
cd C:\Users\r04i28\Documents\squat_viewer

gh repo create squat_viewer --private --source=. --remote=origin --push
```

これで:
- GitHub に private リポジトリ `squat_viewer` が作られる
- ローカルの origin として登録される
- 現在のコミットが push される

確認:
```bat
gh repo view --web
```
ブラウザでリポジトリが開く。

---

## 5. Claude Code で開発

```bat
cd C:\Users\r04i28\Documents\squat_viewer
claude
```

初回はログインを求められる(ブラウザ認証)。

起動したら、自然言語で指示できる。例:
- 「XY プロットに時刻補間を追加して」
- 「チャンネルの表示 ON/OFF チェックボックスを付けて」
- 「ビルドが通るか確認して」
- 「NatNet のライブラリ名を NatNetLibClient.lib に変えて」

Claude Code はファイルを直接編集し、git のコミットも手伝える。

### Claude Code での典型ワークフロー

```
1. claude を起動
2. 「〇〇機能を追加して」と指示
3. Claude が該当ファイルを編集
4. Visual Studio で再ビルド (Ctrl+Shift+B) して動作確認
   (または Claude に「cmake でビルドして」と頼む)
5. 良ければ「変更をコミットして push して」と指示
```

---

## 6. 日常の Git 操作(参考)

```bat
:: 変更を確認
git status
git diff

:: コミット
git add .
git commit -m "説明"

:: GitHub に反映
git push

:: 履歴を見る
git log --oneline
```

Claude Code に「コミットして」と言えば、これらを代行してくれる。

---

## 注意点

- **CSV データファイル**は .gitignore で除外している(実験データはリポジトリに入れない方針)。
  残したいものは `sample_` で始まる名前にするか、.gitignore を編集する。
- **ビルド成果物**(out/, *.dll など)はコミットしない。
  これらは各自の環境で再ビルドする。
- **NatNet SDK 本体**はリポジトリに含めない(ライセンス・サイズの都合)。
  各自 CMakeLists.txt の NATNET_ROOT を自分の環境に合わせる。
