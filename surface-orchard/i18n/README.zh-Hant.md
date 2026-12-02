[English](../README.md) · [العربية](README.ar.md) · [Español](README.es.md) · [Français](README.fr.md) · [日本語](README.ja.md) · [한국어](README.ko.md) · [Tiếng Việt](README.vi.md) · [中文 (简体)](README.zh-Hans.md) · [中文（繁體）](README.zh-Hant.md) · [Deutsch](README.de.md) · [Русский](README.ru.md)

![Surface Orchard](../assets/surface-orchard.jpg)

# Surface Orchard

這是為 Surface Book 2 開發 macOS 驅動程式的獨立專案。我們分別記錄編譯結果與實機驗證，不把兩者混為一談。

Intel 內顯已通過 Metal 訓練測試。內建 Marvell Wi-Fi 已連上 5 GHz 網路，透過 DHCP 取得位址並完成 HTTPS 傳輸。載入韌體後系統辨識出藍牙，使用者也已確認觸控螢幕可用。藍牙配對與 AirDrop 尚未驗證，GTX 1060 仍無法執行 CUDA。

[Surface Book 2: hardware tests & rollback (EN)](../docs/FIELD-GUIDE.md)

以下指令只會執行測試，不會安裝驅動程式。從 USB 隨身碟試開機不會取代內部磁碟上的 macOS 開機設定。

```sh
python3 -m unittest discover -s tests -v
bash scripts/test_sgemm.sh --intel-validation
```

[實機測試指南 (EN)](../docs/HARDWARE-TRIAL.md) · [README (English)](../README.md)

## 支持專案

<!-- support:start -->
[![GitHub Sponsors](https://img.shields.io/badge/GitHub-Sponsors-EA4AAA?style=for-the-badge&logo=githubsponsors&logoColor=white)](https://github.com/sponsors/lachlanchen)
[![LazyingArt Support](https://img.shields.io/badge/LazyingArt-Support-0EA5E9?style=for-the-badge)](https://chat.lazying.art/donate)
[![PayPal Support](https://img.shields.io/badge/PayPal-Support-00457C?style=for-the-badge&logo=paypal&logoColor=white)](https://paypal.me/RongzhouChen)
[![Stripe Support](https://img.shields.io/badge/Stripe-Support-635BFF?style=for-the-badge&logo=stripe&logoColor=white)](https://buy.stripe.com/aFadR8gIaflgfQV6T4fw400)
<!-- support:end -->
