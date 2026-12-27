# HOI4 Event Customize（Hearts of Iron IV イベントテキスト編集ツール）

![Windows 10/11](https://img.shields.io/badge/Windows-10%20%2F%2011-315879)
![Friends: Pure Mod](https://img.shields.io/badge/フレンド側-純粋な%20Workshop%20Mod（DLL不要）-26866e)
![License: CC BY-NC-ND 4.0](https://img.shields.io/badge/License-CC%20BY--NC--ND%204.0-e5a93c)

[English](README.md) | [简体中文](README.zh-CN.md) | **日本語**

**Hearts of Iron IV（`v1.20.2.1`）** 向けの外部イベントコントロールツール＆純粋な Steam ワークショップ Mod です。シングルプレイや同意済みのプライベートマルチプレイで、**次に発生する 3 つのイベント（タイトル・本文・最大 4 つの選択肢ボタン）** をリアルタイムに書き換えたり、一部だけこっそり変更したりできます。

- **フレンド側は DLL 不要（純粋な Mod のみ）**：フレンドは Steam ワークショップの Mod をサブスクライブするだけ。EXE の実行も DLL の導入も一切不要です。
- **全面書き換えも、ちょっとした改変も自在**：タイトル・本文・ボタン（1〜4）を丸ごと差し替えることも、キーワード置換で元のイベント文の数文字だけを書き換えることも可能です。
- **リアルタイム取得＆ホットパッチ**：発生したイベントの原文を自動で取得し、スロットへ読み込んで微調整したり、画面に表示中のイベントウィンドウをその場で書き換えたりできます。
- **イベント辞書検索を内蔵**：HOI4 本体（および任意でローカル Mod）のイベントローカライズを検索し、発生前に原文を確認しながら編集できます。
- **ネイティブイベントの即時発生**：任意のタイミングで国家イベント・世界ニュースイベントをカスタム文面とボタン（1〜4 個）付きでポップアップできます。
- **スマホ LAN リモコン対応**：同じ Wi-Fi 内のスマートフォンから QR コード＋4 桁 PIN で操作可能。フルスクリーンのゲーム画面を切り替えずに撮影・ドッキリ操作ができます。

> **補足：** 現在のコントローラー画面 UI は簡体字中国語（`webui/`）で提供されています。Mod の内蔵文字テーブルは ASCII、句読点、HOI4 カラーコード（`§R` `§G` `§Y` `§C` `§W` `§!`）、および 4,100 字以上の簡体字に対応しています。

![デスクトップ版イベントコントローラー（3スロット＆内蔵プリセット表示）](docs/controller-desktop.png)

[モバイル版（幅 390px）の画面を見る](docs/controller-mobile.png)

```text
ホスト PC（Windows）                    HOI4 マルチプレイセッション
┌───────────────────────────┐           ┌────────────────────────────────┐
│ デスクトップ管理 ⇄ ローカル橋 │ ──ゲーム同期──▶ │ ホスト ＋ フレンド（純粋Modのみ） │
└─────────────▲─────────────┘           └────────────────────────────────┘
              │ 同一 LAN（Wi-Fi）＋ 4 桁 PIN
         スマートフォン
```

## フレンド側の準備（10 秒）

1. ホストから共有された純粋な Steam ワークショップ Mod をサブスクライブします。
2. Paradox Launcher のプレイセットで有効化し、同じゲームバージョンでロビーに参加します。
3. **フレンド側の PC には `version.dll` や `HOI4EventPrank.exe` を絶対に入れないでください。**

## ホスト側の準備（30 秒）

1. [GitHub Releases](https://github.com/SeJuneJP/hoi4-event-customize/releases) から `HOI4-Event-Customize-v1.0.0-win64.zip` をダウンロードし、フォルダ構造を保ったまま展開します。
2. Hearts of Iron IV を完全に終了してから `HOI4EventPrank.exe` を起動します。
3. **ワンクリック配備**（`一键部署`）を開き、**ホストブリッジ**（`version.dll`・ホスト PC 専用）と **純粋 Mod**（`hoi4_event_prank`）を導入します。自動検出されない場合は `hoi4.exe` があるフォルダを指定してください。
4. Paradox Launcher で Mod を有効にしてゲームを起動し、プレイ開始後に接続状態と `Mod Token` の準備完了を確認します。
5. **次の 3 イベント**スロットを編集（または内蔵プリセットを適用）して同期、あるいはネイティブイベントを即時発生させます。

Steam ワークショップへのアップロード手順、スマホ QR リモコン、トラブルシューティング、アンインストール方法などの詳細は [日本語ユーザーガイド](docs/USER_GUIDE.ja.md) をご覧ください。

## ソースからのビルド

必要環境：Windows x64、CMake 3.21+、Ninja、MinGW-w64 UCRT x64（`PATH` 設定済み）、Node.js 20+。

```powershell
# 純粋 Mod と文字テーブルを再生成（任意・生成済みファイルはリポジトリに含まれます）
node scripts/generate_charset_mod.mjs
node scripts/verify_mod.mjs

# 全体ビルド（コントローラー EXE・ホストブリッジ DLL・全 8 件の CTest）とパッケージ生成
powershell -NoProfile -ExecutionPolicy Bypass -File scripts/package_release.ps1
```

成果物は `dist/` に出力されます：
- `dist/HOI4-Event-Customize-v1.0.0-win64.zip`：ホスト用リリースアーカイブ（外部ランタイム不要）。
- `dist/workshop_mod/hoi4_event_prank/`：Steam ワークショップ向けの純粋 Mod フォルダ（実行ファイル・DLL 不含）。

## ライセンス

本プロジェクトは **クリエイティブ・コモンズ 表示-非営利-改変禁止 4.0 国際（`CC BY-NC-ND 4.0`）** ライセンスのもとで公開されています。全文は [LICENSE](LICENSE) をご確認ください。

- **表示（`BY`）**：紹介や動画投稿の際は、作者名と本リポジトリへのリンクを明記してください。
- **非営利（`NC`）**：販売・有料公開・マネタイズ配布など、あらゆる商用利用を禁止します。
- **改変禁止（`ND`）**：個人利用および私的な改変は許可されますが、**許可なく改変版を再配布したり、第三者の Mod パック・統合パック（二次統合）へ同梱して再配布することは禁止**されています。

同梱されているサードパーティライブラリ（`cpp-httplib`、`nlohmann/json`、`qrcode.js`、`MinHook`）は、それぞれの元のオープンソースライセンスに従います。本プロジェクトは Paradox Interactive AB および Valve Corporation とは無関係です。
