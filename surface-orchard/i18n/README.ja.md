[English](../README.md) · [العربية](README.ar.md) · [Español](README.es.md) · [Français](README.fr.md) · [日本語](README.ja.md) · [한국어](README.ko.md) · [Tiếng Việt](README.vi.md) · [中文 (简体)](README.zh-Hans.md) · [中文（繁體）](README.zh-Hant.md) · [Deutsch](README.de.md) · [Русский](README.ru.md)

![Surface Orchard](../assets/surface-orchard.jpg)

# Surface Orchard

Surface Book 2 で macOS を動かすための独立したドライバー開発プロジェクトです。ビルドの成功と実機での動作確認を区別して記録します。

Intel GPU では Metal による学習を確認しました。内蔵 Marvell Wi-Fi は 5 GHz で接続し、DHCP と HTTPS 通信に成功しました。ファームウェアの読み込み後に Bluetooth が認識され、タッチスクリーンの動作も利用者が確認しました。ペアリングと AirDrop は未検証で、GTX 1060 での CUDA 実行には対応していません。

[Surface Book 2: hardware tests & rollback (EN)](../docs/FIELD-GUIDE.md)

以下のコマンドはドライバーをインストールせずにテストを実行します。USB から試験起動しても、内蔵ディスクの通常の起動設定は変わりません。

```sh
python3 -m unittest discover -s tests -v
bash scripts/test_sgemm.sh --intel-validation
```

[実機テストの手順 (EN)](../docs/HARDWARE-TRIAL.md) · [README (English)](../README.md)

## 開発を支援する

<!-- support:start -->
[![GitHub Sponsors](https://img.shields.io/badge/GitHub-Sponsors-EA4AAA?style=for-the-badge&logo=githubsponsors&logoColor=white)](https://github.com/sponsors/lachlanchen)
[![LazyingArt Support](https://img.shields.io/badge/LazyingArt-Support-0EA5E9?style=for-the-badge)](https://chat.lazying.art/donate)
[![PayPal Support](https://img.shields.io/badge/PayPal-Support-00457C?style=for-the-badge&logo=paypal&logoColor=white)](https://paypal.me/RongzhouChen)
[![Stripe Support](https://img.shields.io/badge/Stripe-Support-635BFF?style=for-the-badge&logo=stripe&logoColor=white)](https://buy.stripe.com/aFadR8gIaflgfQV6T4fw400)
<!-- support:end -->
