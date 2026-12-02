[English](../README.md) · [العربية](README.ar.md) · [Español](README.es.md) · [Français](README.fr.md) · [日本語](README.ja.md) · [한국어](README.ko.md) · [Tiếng Việt](README.vi.md) · [中文 (简体)](README.zh-Hans.md) · [中文（繁體）](README.zh-Hant.md) · [Deutsch](README.de.md) · [Русский](README.ru.md)

![Surface Orchard](../assets/surface-orchard.jpg)

# Surface Orchard

Surface Book 2에서 macOS를 구동하기 위한 독립 드라이버 개발 프로젝트입니다. 컴파일 성공과 실제 하드웨어 검증 결과를 구분해 기록합니다.

Intel GPU의 Metal 학습을 확인했습니다. 내장 Marvell Wi-Fi는 5 GHz 망에 연결해 DHCP 주소를 받고 HTTPS 통신에 성공했습니다. 펌웨어를 올린 뒤 Bluetooth가 인식되었고 사용자가 터치스크린 동작을 확인했습니다. 페어링과 AirDrop은 미검증이며 GTX 1060에서 CUDA는 작동하지 않습니다.

[Surface Book 2: hardware tests & rollback (EN)](../docs/FIELD-GUIDE.md)

아래 명령은 드라이버를 설치하지 않고 테스트만 실행합니다. USB로 시험 부팅해도 기존 macOS 부팅 설정은 그대로 유지됩니다.

```sh
python3 -m unittest discover -s tests -v
bash scripts/test_sgemm.sh --intel-validation
```

[하드웨어 시험 안내 (EN)](../docs/HARDWARE-TRIAL.md) · [README (English)](../README.md)

## 프로젝트 후원

<!-- support:start -->
[![GitHub Sponsors](https://img.shields.io/badge/GitHub-Sponsors-EA4AAA?style=for-the-badge&logo=githubsponsors&logoColor=white)](https://github.com/sponsors/lachlanchen)
[![LazyingArt Support](https://img.shields.io/badge/LazyingArt-Support-0EA5E9?style=for-the-badge)](https://chat.lazying.art/donate)
[![PayPal Support](https://img.shields.io/badge/PayPal-Support-00457C?style=for-the-badge&logo=paypal&logoColor=white)](https://paypal.me/RongzhouChen)
[![Stripe Support](https://img.shields.io/badge/Stripe-Support-635BFF?style=for-the-badge&logo=stripe&logoColor=white)](https://buy.stripe.com/aFadR8gIaflgfQV6T4fw400)
<!-- support:end -->
