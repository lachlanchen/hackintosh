[English](../README.md) · [العربية](README.ar.md) · [Español](README.es.md) · [Français](README.fr.md) · [日本語](README.ja.md) · [한국어](README.ko.md) · [Tiếng Việt](README.vi.md) · [中文 (简体)](README.zh-Hans.md) · [中文（繁體）](README.zh-Hant.md) · [Deutsch](README.de.md) · [Русский](README.ru.md)

![Surface Orchard](../assets/surface-orchard.jpg)

# Surface Orchard

Laboratorio independiente de controladores para macOS en Surface Book 2. Distinguimos lo que compila de lo que funciona en el equipo real.

La GPU Intel pasó la prueba de entrenamiento con Metal. La tarjeta Marvell interna se conectó a 5 GHz, obtuvo una dirección por DHCP y transfirió datos por HTTPS. Bluetooth apareció tras cargar el firmware y el propietario confirmó el funcionamiento de la pantalla táctil. No se han verificado el emparejamiento ni AirDrop; la GTX 1060 no ejecuta CUDA.

[Surface Book 2: hardware tests & rollback (EN)](../docs/FIELD-GUIDE.md)

Estos comandos ejecutan pruebas locales sin instalar controladores. La prueba por USB conserva el arranque habitual de macOS.

```sh
python3 -m unittest discover -s tests -v
bash scripts/test_sgemm.sh --intel-validation
```

[Guía de la prueba (EN)](../docs/HARDWARE-TRIAL.md) · [README (English)](../README.md)

## Apoyar el proyecto

<!-- support:start -->
[![GitHub Sponsors](https://img.shields.io/badge/GitHub-Sponsors-EA4AAA?style=for-the-badge&logo=githubsponsors&logoColor=white)](https://github.com/sponsors/lachlanchen)
[![LazyingArt Support](https://img.shields.io/badge/LazyingArt-Support-0EA5E9?style=for-the-badge)](https://chat.lazying.art/donate)
[![PayPal Support](https://img.shields.io/badge/PayPal-Support-00457C?style=for-the-badge&logo=paypal&logoColor=white)](https://paypal.me/RongzhouChen)
[![Stripe Support](https://img.shields.io/badge/Stripe-Support-635BFF?style=for-the-badge&logo=stripe&logoColor=white)](https://buy.stripe.com/aFadR8gIaflgfQV6T4fw400)
<!-- support:end -->
