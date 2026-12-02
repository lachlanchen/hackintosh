[English](../README.md) · [العربية](README.ar.md) · [Español](README.es.md) · [Français](README.fr.md) · [日本語](README.ja.md) · [한국어](README.ko.md) · [Tiếng Việt](README.vi.md) · [中文 (简体)](README.zh-Hans.md) · [中文（繁體）](README.zh-Hant.md) · [Deutsch](README.de.md) · [Русский](README.ru.md)

![Surface Orchard](../assets/surface-orchard.jpg)

# Surface Orchard

Независимый проект по разработке драйверов macOS для Surface Book 2. Успешная сборка и работа на реальном устройстве учитываются отдельно.

На графике Intel проверено обучение через Metal. Встроенный адаптер Marvell подключился к сети 5 ГГц, получил адрес по DHCP и выполнил HTTPS-запрос. После загрузки прошивки появился Bluetooth; владелец подтвердил работу сенсорного экрана. Сопряжение и AirDrop не проверены, CUDA на GTX 1060 недоступна.

[Surface Book 2: hardware tests & rollback (EN)](../docs/FIELD-GUIDE.md)

Эти команды запускают тесты без установки драйверов. Пробная загрузка с USB не заменяет настройки загрузки macOS на внутреннем диске.

```sh
python3 -m unittest discover -s tests -v
bash scripts/test_sgemm.sh --intel-validation
```

[Инструкция по проверке (EN)](../docs/HARDWARE-TRIAL.md) · [README (English)](../README.md)

## Поддержать проект

<!-- support:start -->
[![GitHub Sponsors](https://img.shields.io/badge/GitHub-Sponsors-EA4AAA?style=for-the-badge&logo=githubsponsors&logoColor=white)](https://github.com/sponsors/lachlanchen)
[![LazyingArt Support](https://img.shields.io/badge/LazyingArt-Support-0EA5E9?style=for-the-badge)](https://chat.lazying.art/donate)
[![PayPal Support](https://img.shields.io/badge/PayPal-Support-00457C?style=for-the-badge&logo=paypal&logoColor=white)](https://paypal.me/RongzhouChen)
[![Stripe Support](https://img.shields.io/badge/Stripe-Support-635BFF?style=for-the-badge&logo=stripe&logoColor=white)](https://buy.stripe.com/aFadR8gIaflgfQV6T4fw400)
<!-- support:end -->
