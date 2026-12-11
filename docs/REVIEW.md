# Kod incelemesi ve düzeltmeler — 11 Aralık 2026

İnceleme sonucu: uygulama derleniyor, native testleri geçiyor; ancak tam doğrulanmış bir kararlı Windows görev çubuğu ürünü sayılmamalı. Aşağıdaki somut hatalar giderildi. Kalan uyumluluk ve kabul testi eksikleri ayrıca listelendi.

## Giderilen bulgular

| Öncelik | Hata ve etkisi | Düzeltme / kanıt |
| --- | --- | --- |
| P1 | Guardian snapshot'ı büyük bir bellek kopyasıyla üzerine yazılıyordu. Çökme, yarım kayıt veya henüz uygulanmamış region bırakabiliyordu. | İki snapshot tamponu, atomik active index ve önceki/sonraki bölge eşlemesi. Ani host çıkışı ve yayınlama-uygulama arasındaki çıkış testi geçti. |
| P1 | Otomatik gizlemede yalnız pencerenin alt kenarı korunuyordu; HWND aşağı kayınca ekranda kalan üst kenar kesilebiliyordu. | Autohide için üst ve alt 2 fiziksel piksel korunuyor. Üst kenar geometri testi geçti; gerçek 20 açılma döngüsü henüz denenmedi. |
| P1 | WinEvent callback'i doğrudan region durumunu değiştirebiliyordu; iç içe callback işlenmesi güvenli değildi. | Callback yalnız mesaj kuyruğuna bildiriyor. Bölge değişimi controller mesaj işleyicisinde yapılır. Kod incelemesi ve kısa çalışma testi; kasıtlı callback reentrancy testi yok. |
| P1 | UIA sorgusu takılırsa önceki giriş maskesi süresiz kalabiliyordu. Gecikmiş sonuç eski maskeyi geri kurabiliyordu. | Sorgu süresince çalışan 3 saniyelik tek seferlik koruma; timeout'ta kesme kaldırılır ve generation geçersizleştirilir. Boştayken periyodik tarama eklenmedi. Gerçek hung-provider hata enjeksiyonu yapılmadı. |
| P2 | Boş veya zaten tüketilmiş sonuç bildirimi yeni sorgunun tamamlandığı sanılabiliyordu. | Boş batch de generation taşır; tüketilmiş batch UINT64_MAX ile ayrılır. İki yeni regresyon assertion'ı geçti. |
| P2 | Aynı Explorer PID'sinde ilk XAML bağlantısı başarısız olunca aç/kapat tekrar bağlantı kurmuyordu. | Kullanıcının yeniden etkinleştirmesinde hatalı bağlantının PID önbelleği sıfırlanır. Kod incelemesi; bağlantı başarısızlığı enjeksiyonu yapılmadı. |
| P2 | XAML bildirimi click-through hatasını veya bekleme durumunu başarı metniyle örtebiliyordu; Restore defaults hemen başarılı görünüyordu. | İki özellik durumu ayrıldı; görünüm geri yüklemesi tamamlanmadıysa beklediği gösterilir. Başarı gözlenmeden defaults-restored iddiası kaldırıldı. |
| P2 | Aynı pencere sınıfını kullanan paralel tanılama örneği `--exit` isteğini normal uygulama yerine alabiliyordu. | Tanılama için ayrı pencere sınıfı. Kod incelemesiyle doğrulandı. |
| P2 | Aynı HWND/PID/TID yeniden kullanıldığında eski state kabul edilebiliyordu; boyut değişiminde eski full region geri yüklenebiliyordu. | GUID pencere property'siyle sahiplik doğrulaması; yalnız kabul edilen normal/full region'lar boyuttan bağımsız normal bölgeye geri döner. |
| P2 | Bölge geri yükleme başarısızken kurtarma kaydı silinebiliyordu; guardian ölümü izlenmiyordu. | Başarısız restore kaydı korunur; sınırlı guardian retry ve process-handle olayında click-through kapatma eklendi. |

Reentrancy riski Windows tarafından da belgelenir: [Microsoft WinEvent reentrancy](https://learn.microsoft.com/en-us/windows/win32/winauto/guarding-against-reentrancy-in-hook-functions). UIA kayıt ve kaldırma işlemleri aynı ayrı MTA işçisinde kalır: [Microsoft UIA threading](https://learn.microsoft.com/en-us/windows/win32/winauto/uiauto-threading).

## Kalan sınırlar

- Gerçek Discord tıklaması, görünür görev çubuğunda bütün simgeler, tekrar eden autohide, Explorer restart ve fiziksel karma DPI/çoklu monitör kabul testleri yapılmadı. Otomatik testler bunların yerine geçmez.
- Native sistem tepsisi bütünü ve autohide üst/alt 2px şeritleri korunur; bütün boş pikseller geçirgen değildir.
- Explorer içindeki XAML DLL işletim sistemi tarafından yüklü tutulabilir. Görsel değerler geri gelse de modül belleği ve geçici dosya Explorer kapanana kadar kalabilir. Sıfır kalıntı garantisi yoktur.
- Aynı XAML Diagnostics bağlantısını kullanan başka özelleştiricilerle birlikte kullanım doğrulanmadı.
- Donmuş Explorer'da API ve UI dispatcher çağrıları tamamlanmayabilir; sınırlı geri yükleme beklemesi kesin onarım garantisi değildir.
- Son ölçümde ana süreç working set'i 25,2 MiB, private bytes 3,8 MiB. 10 MB toplam bellek hedefi karşılanmış değildir. Beş dakikalık CPU/idle testi yoktur.

## C++ mı Rust mı?

Bu proje için **C++20 ile devam etmek** daha düşük değişiklik riski taşır. Mevcut kod Windows SDK ve C++/WinRT ile doğrudan derleniyor. Rust'a taşıma, aynı Win32/UIA/XAML davranışlarını yeniden uygulamayı gerektirir; Windows sürüm uyumsuzluğu, yanlış bölge hesabı veya olay sıralaması otomatik çözülmez. Bu bir mimari değerlendirmedir; Rust karşılaştırma benchmark'ı yapılmadı.

İki dil de native bir EXE üretebilir; bu uygulamada dilin adı tek başına RAM/CPU sıralaması vermez. EXE boyutu optimizasyon ve bağlama ayarlarına; runtime tüketimi API kullanımına, tarama sayısına, yüklenen bileşenlere ve veri yapısına bağlıdır. Aynı Windows bileşenlerini çağıran Rust sürümünün 10 MB altına düşeceğini varsaymak doğru değildir.

Rust'ın güçlü yanı safe kodda bellek ve sahiplik güvenliğidir. Win32/COM sınırlarında yine API sözleşmelerine, handle yaşam döngüsüne, thread kurallarına ve gerektiğinde unsafe işlemlere dikkat gerekir. [Microsoft windows-rs](https://github.com/microsoft/windows-rs), [Rust: unsafe ve yabancı API sınırları](https://doc.rust-lang.org/book/ch20-01-unsafe-rust.html).

Öncelik dil değişimi yerine görünür görev çubuğu kabul testleri, uzun süreli kaynak ölçümü ve sürüm bazlı uyumluluk olmalıdır. Rust'a geçiş, bellek güvenliği/ekip tercihi nedeniyle ayrıca değerlendirilebilir; bu teslimatta istenmediği için uygulama yeniden yazılmadı.
