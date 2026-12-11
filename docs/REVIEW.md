# Kod incelemesi ve düzeltmeler — 11 Aralık 2026

## Gemini incelemesi sonrası 0.1.1

| Bulgu | Kaynakta görülen durum ve değişiklik |
| --- | --- |
| Opaklık animasyonu | Değişiklik bildirimi sırasında yerel değer hâlâ uygulamanın yazdığı sıfır olabilir. Bu durumda geri yükleme kaydı artık korunuyor. Tema kaynaklı yeni bir yerel değer veya binding ayrıca ele alınıyor. Canlı animasyonla hata yeniden üretilmedi. |
| Tarama zaman aşımı | Önceki zamanlayıcı ardışık istekleri tek süreye sıkıştırabiliyordu. Artık her görev çubuğu grubu için aynı anda bir UIA sorgusu yürür. Olaylar birleşir, tamamlanan sorgu kendi zamanlayıcısını kapatır, eskimiş geometri bırakılır ve yenisi istenir. Gerçek zaman aşımında iki sınırlı yeniden deneme yapılır. Yoğun ve sürekli değişim sırasında normal bölgeye dönülebilir. |
| Diagnostics uç noktası | İlk başarılı bağlantının mutlaka yanlış pencereye gittiği gösterilemedi. Bağlantı kurulup hedef bulunamadığında geri yükleme onayı alınarak sonraki adaydan başlanır. Bağlantı adı ve hedef ağaç Windows sürümüne bağlıdır. Çoklu uç nokta senaryosu denenmedi. |
| XAML hata yarışı | Ana süreç ve ilk abonelik sonucu durum alanını yalnız beklemedeyken günceller. Başarısız Apply çağrısının hemen ardından başarı yazılması kaldırıldı. |
| Explorer yeniden başlama | Erken bağlantı hataları için 1,5 / 3 / 6 saniye sonra sınırlı deneme eklenmiştir. Explorer yeniden başlatma kabul testi yapılmadı. |
| Sistem genelinde WinEvent | Hook kayıtları Explorer PID'sine daraltıldı. Yeniden keşifte değişen PID için hook'lar yenilenir. CPU kazancı ölçülmedi. |
| UIA dirty bildirimi | Bildirimi ana pencere teslim aldığında bayrak temizlenir. Bir sonraki taramanın başlaması gerekmez. |
| TEMP birikmesi | Aynı DLL sürümü için tek yol kullanılır. EXE yüklemeden önce dosya içeriğini gömülü kaynakla birebir doğrular. Eski 0.1.0 GUID klasörleri otomatik silinmez. |
| Ortak bellek | 16 yuvalı çift tamponun sanal alanı yaklaşık 3 MiB. Bunun iki sürecin özel belleğine ayrı ayrı eklendiği sonucu tek private-bytes sayacından çıkarılamaz. Başlangıçta tüm eşlemeyi sıfırlayan yazma ve güncelleme başına tam snapshot kopyası kaldırıldı. |
| Monitör çıkarma | Son izlenen öğenin Remove bildirimi gelince boş dispatcher kaydı bırakılır. Bildirimin gelmediği veya UI thread'inin asıldığı durumda 3 saniyelik geri yükleme sınırı geçerlidir. Fiziksel monitör sökme testi yapılmadı. |
| Başlangıç yolu ve geniş custom öğe | Startup yol karşılaştırması harf büyüklüğünü dikkate almaz. Geniş bir UIA Custom öğesi yalnız klavye odağı alabildiği için eylem denetimi sayılmaz. Açık bir eylem deseni taşıyan belirsiz geniş öğede güvenli geri dönüş korunur. |

Son x64 Release derlemesinde iki CTest paketi geçti. 15 saniyelik Explorer testinde iki öğe değiştirildi, geri yükleme HRESULT değeri sıfır oldu. Ana süreç working set'i 16,4 MiB, private bytes 2,9 MiB ölçüldü. Görev çubuğu gizliydi ve kapanış öncesi uygulanmış bölge sayısı sıfırdı. Bunlar tek çalışma turu değerleridir. Olay fırtınası, storyboard sırasında çıkış ve fiziksel tıklama bu test kapsamında doğrulanmadı. [0.1.1 çalışma kaydı](live-smoke-0.1.1.txt)

## Önceki 0.1.0 incelemesi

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

0.1.2 sürümünde bekleyen XAML bağlantısında retry engellendi. Elle açma/kapatma retry durumunu sıfırlar. Eski ölçüm geldiğinde geçerli bölgeler 250 ms toleransla korunur. Hedefi bulunamayan başarılı bağlantılar sonraki aday taramasında atlanır. İki CTest paketi geçti. Üç özel senaryonun canlı kabul testleri henüz yapılmadı.
