[English](../README.md) · [العربية](README.ar.md) · [Español](README.es.md) · [Français](README.fr.md) · [日本語](README.ja.md) · [한국어](README.ko.md) · [Tiếng Việt](README.vi.md) · [中文 (简体)](README.zh-Hans.md) · [中文（繁體）](README.zh-Hant.md) · [Deutsch](README.de.md) · [Русский](README.ru.md)

![Surface Orchard](../assets/surface-orchard.jpg)

# Surface Orchard

这是一个为 Surface Book 2 开发 macOS 驱动的独立项目。编译通过和硬件实测是两件事，我们分别记录。

Intel 核显已通过 Metal 训练测试。内置 Marvell Wi-Fi 已在 5 GHz 网络上完成关联、DHCP 和 HTTPS 通信。加载固件后系统识别了蓝牙，用户也确认触摸屏可用。蓝牙配对和隔空投送尚未验证，GTX 1060 仍不能运行 CUDA。

[Surface Book 2: hardware tests & rollback (EN)](../docs/FIELD-GUIDE.md)

以下命令只运行测试，不安装驱动。通过 U 盘试启动不会替换内置磁盘的 macOS 启动配置。

```sh
python3 -m unittest discover -s tests -v
bash scripts/test_sgemm.sh --intel-validation
```

[硬件测试指南 (EN)](../docs/HARDWARE-TRIAL.md) · [README (English)](../README.md)

## 支持项目

<!-- support:start -->
[![GitHub Sponsors](https://img.shields.io/badge/GitHub-Sponsors-EA4AAA?style=for-the-badge&logo=githubsponsors&logoColor=white)](https://github.com/sponsors/lachlanchen)
[![LazyingArt Support](https://img.shields.io/badge/LazyingArt-Support-0EA5E9?style=for-the-badge)](https://chat.lazying.art/donate)
[![PayPal Support](https://img.shields.io/badge/PayPal-Support-00457C?style=for-the-badge&logo=paypal&logoColor=white)](https://paypal.me/RongzhouChen)
[![Stripe Support](https://img.shields.io/badge/Stripe-Support-635BFF?style=for-the-badge&logo=stripe&logoColor=white)](https://buy.stripe.com/aFadR8gIaflgfQV6T4fw400)
<!-- support:end -->
