[English](../README.md) · [العربية](README.ar.md) · [Español](README.es.md) · [Français](README.fr.md) · [日本語](README.ja.md) · [한국어](README.ko.md) · [Tiếng Việt](README.vi.md) · [中文 (简体)](README.zh-Hans.md) · [中文（繁體）](README.zh-Hant.md) · [Deutsch](README.de.md) · [Русский](README.ru.md)

![Surface Orchard](../assets/surface-orchard.jpg)

# Surface Orchard

Laboratoire indépendant consacré aux pilotes macOS du Surface Book 2. Une compilation réussie ne remplace pas un essai sur la machine.

Le GPU Intel a réussi le test d’entraînement avec Metal. La carte Marvell interne s’est connectée en 5 GHz, a reçu une adresse par DHCP et a transmis des données en HTTPS. Bluetooth est apparu après le chargement du micrologiciel et le propriétaire a confirmé le fonctionnement de l’écran tactile. L’appairage et AirDrop restent à vérifier ; CUDA n’est pas disponible sur la GTX 1060.

[Surface Book 2: hardware tests & rollback (EN)](../docs/FIELD-GUIDE.md)

Les commandes ci-dessous lancent les tests sans installer de pilote. L’essai sur clé USB préserve le démarrage habituel de macOS.

```sh
python3 -m unittest discover -s tests -v
bash scripts/test_sgemm.sh --intel-validation
```

[Guide de l’essai (EN)](../docs/HARDWARE-TRIAL.md) · [README (English)](../README.md)

## Soutenir le projet

<!-- support:start -->
[![GitHub Sponsors](https://img.shields.io/badge/GitHub-Sponsors-EA4AAA?style=for-the-badge&logo=githubsponsors&logoColor=white)](https://github.com/sponsors/lachlanchen)
[![LazyingArt Support](https://img.shields.io/badge/LazyingArt-Support-0EA5E9?style=for-the-badge)](https://chat.lazying.art/donate)
[![PayPal Support](https://img.shields.io/badge/PayPal-Support-00457C?style=for-the-badge&logo=paypal&logoColor=white)](https://paypal.me/RongzhouChen)
[![Stripe Support](https://img.shields.io/badge/Stripe-Support-635BFF?style=for-the-badge&logo=stripe&logoColor=white)](https://buy.stripe.com/aFadR8gIaflgfQV6T4fw400)
<!-- support:end -->
