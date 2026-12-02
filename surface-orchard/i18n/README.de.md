[English](../README.md) · [العربية](README.ar.md) · [Español](README.es.md) · [Français](README.fr.md) · [日本語](README.ja.md) · [한국어](README.ko.md) · [Tiếng Việt](README.vi.md) · [中文 (简体)](README.zh-Hans.md) · [中文（繁體）](README.zh-Hant.md) · [Deutsch](README.de.md) · [Русский](README.ru.md)

![Surface Orchard](../assets/surface-orchard.jpg)

# Surface Orchard

Ein unabhängiges Treiberprojekt für macOS auf dem Surface Book 2. Wir halten getrennt fest, was sich kompilieren lässt und was auf dem Gerät nachweislich funktioniert.

Die Intel-GPU hat den Metal-Trainingstest bestanden. Das interne Marvell-WLAN hat im 5-GHz-Netz über DHCP eine Adresse erhalten und eine HTTPS-Anfrage übertragen. Nach dem Laden der Firmware wurde Bluetooth erkannt; der Besitzer hat den Touchscreen getestet. Kopplung und AirDrop sind nicht bestätigt, CUDA auf der GTX 1060 ist nicht verfügbar.

[Surface Book 2: hardware tests & rollback (EN)](../docs/FIELD-GUIDE.md)

Die folgenden Befehle führen Tests aus, ohne Treiber zu installieren. Der USB-Test lässt die Startkonfiguration auf dem internen Laufwerk unverändert.

```sh
python3 -m unittest discover -s tests -v
bash scripts/test_sgemm.sh --intel-validation
```

[Anleitung zum Hardwaretest (EN)](../docs/HARDWARE-TRIAL.md) · [README (English)](../README.md)

## Projekt unterstützen

<!-- support:start -->
[![GitHub Sponsors](https://img.shields.io/badge/GitHub-Sponsors-EA4AAA?style=for-the-badge&logo=githubsponsors&logoColor=white)](https://github.com/sponsors/lachlanchen)
[![LazyingArt Support](https://img.shields.io/badge/LazyingArt-Support-0EA5E9?style=for-the-badge)](https://chat.lazying.art/donate)
[![PayPal Support](https://img.shields.io/badge/PayPal-Support-00457C?style=for-the-badge&logo=paypal&logoColor=white)](https://paypal.me/RongzhouChen)
[![Stripe Support](https://img.shields.io/badge/Stripe-Support-635BFF?style=for-the-badge&logo=stripe&logoColor=white)](https://buy.stripe.com/aFadR8gIaflgfQV6T4fw400)
<!-- support:end -->
