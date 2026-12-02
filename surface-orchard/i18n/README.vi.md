[English](../README.md) · [العربية](README.ar.md) · [Español](README.es.md) · [Français](README.fr.md) · [日本語](README.ja.md) · [한국어](README.ko.md) · [Tiếng Việt](README.vi.md) · [中文 (简体)](README.zh-Hans.md) · [中文（繁體）](README.zh-Hant.md) · [Deutsch](README.de.md) · [Русский](README.ru.md)

![Surface Orchard](../assets/surface-orchard.jpg)

# Surface Orchard

Dự án độc lập phát triển trình điều khiển macOS cho Surface Book 2. Kết quả biên dịch và kết quả thử trên máy thật được ghi nhận riêng.

GPU Intel đã vượt qua bài thử huấn luyện bằng Metal. Wi-Fi Marvell tích hợp đã kết nối mạng 5 GHz, nhận địa chỉ qua DHCP và truyền dữ liệu HTTPS. Bluetooth xuất hiện sau khi nạp firmware; chủ máy đã xác nhận màn hình cảm ứng hoạt động. Chưa xác minh ghép đôi hay AirDrop; GTX 1060 chưa chạy được CUDA.

[Surface Book 2: hardware tests & rollback (EN)](../docs/FIELD-GUIDE.md)

Các lệnh dưới đây chạy thử nghiệm mà không cài trình điều khiển. Khởi động thử từ USB không thay đổi cấu hình khởi động macOS trên ổ trong.

```sh
python3 -m unittest discover -s tests -v
bash scripts/test_sgemm.sh --intel-validation
```

[Hướng dẫn thử trên máy (EN)](../docs/HARDWARE-TRIAL.md) · [README (English)](../README.md)

## Ủng hộ dự án

<!-- support:start -->
[![GitHub Sponsors](https://img.shields.io/badge/GitHub-Sponsors-EA4AAA?style=for-the-badge&logo=githubsponsors&logoColor=white)](https://github.com/sponsors/lachlanchen)
[![LazyingArt Support](https://img.shields.io/badge/LazyingArt-Support-0EA5E9?style=for-the-badge)](https://chat.lazying.art/donate)
[![PayPal Support](https://img.shields.io/badge/PayPal-Support-00457C?style=for-the-badge&logo=paypal&logoColor=white)](https://paypal.me/RongzhouChen)
[![Stripe Support](https://img.shields.io/badge/Stripe-Support-635BFF?style=for-the-badge&logo=stripe&logoColor=white)](https://buy.stripe.com/aFadR8gIaflgfQV6T4fw400)
<!-- support:end -->
