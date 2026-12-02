[English](../README.md) · [العربية](README.ar.md) · [Español](README.es.md) · [Français](README.fr.md) · [日本語](README.ja.md) · [한국어](README.ko.md) · [Tiếng Việt](README.vi.md) · [中文 (简体)](README.zh-Hans.md) · [中文（繁體）](README.zh-Hant.md) · [Deutsch](README.de.md) · [Русский](README.ru.md)

![Surface Orchard](../assets/surface-orchard.jpg)

# Surface Orchard

مختبر مستقل لتطوير برامج تشغيل macOS على Surface Book 2. نختبر كل مكوّن على الجهاز الفعلي، ولا نعتبر نجاح البناء دليلاً على أنه يعمل.

اجتاز معالج Intel الرسومي اختبار تدريب باستخدام Metal. اتصلت بطاقة Marvell الداخلية بشبكة 5 GHz وحصلت على عنوان عبر DHCP، ونجح طلب HTTPS عبرها. ظهر Bluetooth بعد تحميل البرنامج الثابت، وأكّد المالك عمل شاشة اللمس. لم نتحقق من الاقتران أو AirDrop، ولا يعمل CUDA على GTX 1060.

[Surface Book 2: hardware tests & rollback (EN)](../docs/FIELD-GUIDE.md)

تشغّل الأوامر أدناه اختبارات محلية ولا تثبّت برنامج تشغيل. احتفظ بمسار إقلاع macOS المعتاد عند تجربة الإقلاع من USB.

```sh
python3 -m unittest discover -s tests -v
bash scripts/test_sgemm.sh --intel-validation
```

[دليل التجربة (EN)](../docs/HARDWARE-TRIAL.md) · [README (English)](../README.md)

## دعم المشروع

<!-- support:start -->
[![GitHub Sponsors](https://img.shields.io/badge/GitHub-Sponsors-EA4AAA?style=for-the-badge&logo=githubsponsors&logoColor=white)](https://github.com/sponsors/lachlanchen)
[![LazyingArt Support](https://img.shields.io/badge/LazyingArt-Support-0EA5E9?style=for-the-badge)](https://chat.lazying.art/donate)
[![PayPal Support](https://img.shields.io/badge/PayPal-Support-00457C?style=for-the-badge&logo=paypal&logoColor=white)](https://paypal.me/RongzhouChen)
[![Stripe Support](https://img.shields.io/badge/Stripe-Support-635BFF?style=for-the-badge&logo=stripe&logoColor=white)](https://buy.stripe.com/aFadR8gIaflgfQV6T4fw400)
<!-- support:end -->
