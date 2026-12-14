# ClearTaskbar: test planı ve sonuç kaydı

Bu matris manuel kabul testlerini ve yürütülmüş testlerin kaydını ayırır. Aşağıdaki **Not tested** satırları doğrulanmamıştır. Uygulamanın başlayabilmesi, XAML özellik sayacı veya `WindowFromPoint` sonucu fiziksel click-through testinin yerine geçmez.

## Ortam kaydı

Her test turunda şu bilgileri kaydedin:

- Windows sürümü, tam build ve güncelleme numarası.
- EXE sürümü/commit ve SHA-256; derleyici ve SDK sürümü.
- Monitör sayısı, çözünürlük, ölçek, yerleşim ve ana monitör.
- Otomatik gizleme açık/kapalı, görev çubuğu hizalaması ve simge ayarları.
- TranslucentTB, Windhawk, ExplorerPatcher veya başka shell değiştiricilerinin çalışıp çalışmadığı.
- Sonuç, tekrar sayısı, hata/diagnostic kaydı ve varsa görsel kanıt.

## İşlev ve kararlılık matrisi

| Kimlik | Senaryo | Başarı ölçütü | Durum |
| --- | --- | --- | --- |
| B01 | Temiz Release derlemesi | Belgelenen build komutu hatasız tamamlanır; AMD64 PE EXE oluşur. | Passed — MSVC 19.44 / SDK 26100 |
| B02 | Temiz makinede taşınabilir başlatma | Kurulum veya yönetici istemi olmadan başlar; istenmeyen runtime bağımlılığı yoktur. | Not tested |
| B03 | İkinci kez başlatma | İki bağımsız yönetici aynı taskbar'ı değiştirmez. | Not tested |
| C01 | Arkada başka süreç penceresi, solda boş taskbar alanı | Sol click doğrudan arkadaki denetime gider; pencere normal şekilde etkinleşir. | Not tested |
| C02 | Uygulama grubu ile tepsi arasındaki boşluk | Alttaki gerçek pencere tıklama alır. | Not tested |
| C03 | Discord alt kontrolleri taskbar arkasında | Ayarlar, mikrofon ve kulaklık denetimleri ayrı ayrı gerçek tıklamayla çalışır. | Not tested |
| C04 | Boş alanda sağ/orta click ve wheel | Arkadaki uygulama kendi doğal girdisini alır; olay iki kez gönderilmez. | Not tested |
| C05 | Boş alanda basıp sürükleme ve bırakma | Arkadaki uygulamanın capture/sürükleme davranışı bozulmaz. | Not tested |
| C06 | Start, Search, Task View ve uygulama simgeleri | İlgili görünür denetimler açılır; sağ click/jump list davranışı korunur. | Not tested |
| C07 | Saat, tarih, bildirimler ve hızlı ayarlar | Görünür denetimler doğru paneli açar. | Not tested |
| C08 | Tray overflow ve uygulama tray simgesi | Gizli simge paneli ile ClearTaskbar menüsüne ulaşılabilir. | Not tested |
| C09 | Click-through kapatma | Normal görev çubuğu giriş alanı geri döner. | Not tested |
| D01 | Tek uygulama açma/kapatma | Yeni/taşınmış simge kesilmez; son yerleşimde boşluk maskesi günceldir. | Not tested |
| D02 | Çok sayıda uygulamayı art arda açma/kapatma | Eksik UIA snapshot'ı taskbar denetimlerini yok etmez. | Not tested |
| D03 | Pin/unpin, simge sürükleme ve sıralama | Sınırlar son yerleşime güncellenir; sürükleme kesilmez. | Not tested |
| D04 | Sol ve orta hizalama; etiket/overflow değişimi | Desteklenen yerleşim doğru ölçülür; belirsiz durumda güvenli geri dönüş olur. | Not tested |
| D05 | Tray simgesi ekleme/çıkarma ve saat metni değişimi | Tepsi genişliğindeki değişim korunur. | Not tested |
| A01 | Autohide kapalı başlatma | Windows ayarı değiştirilmez; görev çubuğu görünür kalır. | Not tested |
| A02 | Autohide açık, taskbar gizliyken başlatma | Fareyi alt kenarın sol/orta/sağ noktasına götürünce native taskbar açılır. | Not tested |
| A03 | Autohide açılma/kapanma, 20 tekrar | Her tekrarda görev çubuğu tekrar açılabilir; region kalıcı olarak yanlış kalmaz. | Not tested |
| A04 | Çalışırken Windows autohide ayarını değiştirme | Explorer'ın yeni durumu korunur; gerekiyorsa ölçüm yenilenir. | Not tested |
| A05 | Açık taskbar'ın boş alanından arkadaki uygulamaya geçiş | Uygulama girdisi alınır; sonraki alt kenar açılması çalışır. | Not tested |
| A06 | Tablet/katlanan görev çubuğu varsa | Explorer'a ait dar bölge ezilmez; desteklenmiyorsa normal davranış korunur. | Not tested |
| M01 | İki monitör, %100/%150 ölçek | Her monitörde uygulama ve tray sınırları fiziksel piksellerle doğru eşleşir. | Not tested |
| M02 | %125/%175/%200 ve özel ölçek | İkon kenarları kesilmez; boşluklara taşan ölçek hatası olmaz. | Not tested |
| M03 | Negatif X/Y koordinatlı monitör | Ana monitörün solunda/üstünde doğru hedefleme olur. | Not tested |
| M04 | Ana monitörü değiştirme | Yeni ana/ikincil taskbar rolleri keşfedilir. | Not tested |
| M05 | Monitör takma/çıkarma, çözünürlük/DPI değişimi | Eski HWND/bounds kullanılmaz; yeni yerleşim güvenli yenilenir. | Not tested |
| M06 | İkincil taskbar gösterme ayarını değiştirme | Oluşturulan veya kaldırılan taskbar'lar doğru yönetilir. | Not tested |
| V01 | Şeffaflığı açma | Taskbar arkasındaki desen/hareket, simgelerin arkası dahil görünür; opak brush kalmaz. | Not tested |
| V02 | Şeffaflığı kapatma | Orijinal background/kenarlık görünümü geri döner. | Not tested |
| V03 | Açık/koyu tema, accent ve yüksek karşıtlık | Tema değişimi kararlı; desteklenmeyen görünüm yanlış başarı bildirmez. | Not tested |
| V04 | Tam ekran uygulamaya geçiş/dönüş | Beyaz/siyah kalıcı yüzey veya takılı taskbar oluşmaz. | Not tested |
| R01 | Menüden Exit | Region ve XAML değişiklikleri geri alınır; tray simgesi kaybolur. | Not tested |
| R02 | Restore defaults | Belgelenen varsayılanlar geri gelir; görev çubuğu kullanılabilir kalır. | Not tested |
| R03 | Ana EXE'yi zorla sonlandırma | Koruyucu süreç sahip olunan region'ı geri alır; geçerli diğer bölgeyi ezmez. | Not tested |
| R04 | Explorer yeniden başlatma | Yeni taskbar handle'ları ve tray simgesi tekrar kurulur; yeni maskeler uygulanır. | Not tested |
| R05 | Kilitle/aç, uyku/uyanma, kullanıcı oturumu | Bozulmuş maskeler veya tekrar eden süreçler oluşmaz. | Not tested |
| R06 | UIA erişimi başarısız/timeout veya eksik geometri | Uygulama kesmesi kaldırılır; tray arayüzü yanıt verir; hata başarı sayılmaz. | Not tested |
| R07 | XAML Diagnostics payload yüklenememesi | Görsel özellik başarısızlığı açık kalır; click-through durumu ayrı değerlendirilir. | Not tested |
| R08 | Başka XAML/taskbar değiştiricisi etkin | Çatışma, geri yükleme ve destek sınırı kaydedilir; körlemesine sahiplik alınmaz. | Not tested |
| S01 | Start with Windows aç/kapat | Kullanıcıya ait başlangıç girdisi doğru EXE'yi hedefler; kapatınca kaldırılır. | Not tested |
| S02 | EXE yolu boşluk ve Türkçe karakter içeriyor | Başlatma, payload çıkarma ve başlangıç komutu doğru çalışır. | Not tested |

## Gerçek click-through kabul prosedürü

1. Önce click-through kapalıyken taskbar'ın arkasına başka süreçteki bir test penceresini yerleştirin. Görev çubuğunun boş alanının tıklamayı engellediğini doğrulayın.
2. Aynı pencereyi ve aynı koordinatı koruyarak click-through'u açın. Arkadaki denetimin gerçek fare olayını aldığını doğrulayın. Test penceresi `WM_LBUTTONDOWN`/`WM_LBUTTONUP` sayısını ve tıklama koordinatını kaydedebilir.
3. Aynı anda Start, bir uygulama simgesi, saat ve sistem tepsisinin çalıştığını deneyin. Bütün taskbar'ın click-through olması bu testi geçirmez.
4. Farklı boşluklarda right click, wheel ve drag deneyin. Yalnız görsel ekran görüntüsü girdi geçişini kanıtlamaz.
5. Click-through'u kapatın ve başlangıç davranışının geri geldiğini doğrulayın.

Otomatik gizleme kapalıyken standart büyütülmüş uygulama taskbar'ın arkasında olmayabilir. Test penceresinin veya Discord kontrolünün fiziksel olarak ilgili koordinatın arkasında bulunduğu önce doğrulanmalıdır. ClearTaskbar'ın çalışma alanını değiştirmesi beklenmez.

## Kaynak tüketimi ölçümü

Başlangıç ve UIA ilk keşfinden sonra en az 60 saniye sakinleşme süresi bırakın. Ardından boşta en az 5 dakika, uygulama açma/kapatma sırasında ayrı bir örnek alın. Örnekleme aracının kendi yükünü belirtin.

| Ölçüm | Kaydedilecek veri | Durum |
| --- | --- | --- |
| Idle CPU | Ana süreç ve koruyucu sürecin CPU time farkı / duvar saati; toplam ve mantıksal CPU sayısına göre yorum. | Not tested |
| Bellek | Her sürecin working set ve private bytes değeri; Explorer başlangıç/sonrası farkı ayrı. | Not tested |
| Olay yükü | Idle sırasında yenileme sayısı; sürekli polling veya kendi region olayından kaynaklanan döngü bulunmaması. | Not tested |
| Kaynak sızıntısı | 100 toggle/yerleşim değişimi öncesi-sonrası handle, GDI ve bellek eğilimi. | Not tested |
| Dinamik tepki | Simge ekleme/çıkarma sonrası doğru maskeye dönüş süresi ve animasyon sırasında kesilme. | Not tested |

10 MB altında RAM ve sıfıra yakın CPU birer hedeftir. Sonuç, kullanılan ölçütün adı ve bütün ilgili süreçler belirtilmeden bu hedeflere ulaşıldığı şeklinde sunulmamalıdır. Çalışmayan veya ölçülmeyen bir özellik için “destekleniyor” ifadesi yerine kapsam ve test durumu yazılmalıdır.

## Yürütülmüş testler

### 11 Aralık 2026 — yerel Release

Ortam: Windows 11 26H2, build 26300.9974; MSVC 19.44.35230; Windows SDK 10.0.26100.0. Masaüstü tanılamasında bir görev çubuğu bulundu; otomatik gizleme açıktı. Fiziksel çoklu monitör matrisi çalıştırılmadı.

`cmake --build work/build --config Release -- /m:1 /nr:false` başarılı; derleme sırasında bildirilen uyarı yok. `ctest --test-dir work/build -C Release --output-on-failure`: **2/2 Passed**. Bunlar iki test çalıştırılabilir dosyasıdır; içeride birden çok assertion bulunur.

- `region_tests`: negatif ekran koordinatları, ölçeklenmiş fiziksel piksel sınırları, dikdörtgen kesişimi, RTL, iki piksellik alt kenar, boş/geçersiz geometri reddi, gerçek farklı süreçlerde `WindowFromPoint` ile boşluk ve simge hedeflemesi, temiz geri yükleme.
- Aynı test: yardımcı ana sürecin destructor çalıştırmadan sona ermesi sonrası guardian geri yüklemesi; yeni snapshot yayımlanmışken henüz `SetWindowRgn` uygulanmadan sona erme sonrası önceki bölgenin kurtarılması.
- `scanner_tests`: bir native düğmenin fiziksel konumu; ikinci düğme eklenince 1→2 kontrol ve yeni generation; geçersiz HWND'nin ve çoğu taskbar'ı kaplayan belirsiz kontrolün güvenli reddi; dirty event gözlendi.

Bu native testler uygulamaya ait geçici pencereleri kullanır. Gerçek Explorer görev çubuğuna region uygulayan veya fiziksel mouse girdisi gönderen testler değildir. Tam test çıktısı [test-results.txt](test-results.txt) içindedir.

### Gerçek Explorer üzerinde kısa çalışma testi

`ClearTaskbar.exe --smoke-test <rapor>` 15 saniye çalıştı ve kendiliğinden kapandı. Kaydedilen sonuç:

```text
Taskbars=1 autoHide=1 regions=0
XamlHRESULT=0x0 appliedBackgrounds=2
refreshCount=1 resultCount=1 dirtyGeneration=1
mainWorkingSetBytes=20250624 mainPrivateBytes=2854912
XamlRestoreHRESULT=0x0 remainingRegions=0
```

Bu kayıt, iki tanınan XAML öğesinin değiştirilip geri yükleme onayı alındığını doğrular. Görev çubuğu gizli olduğu için giriş maskesi uygulanmadı. Görsel tam şeffaflık, kullanıcı tıklaması, tüm simgeler, tepsi ve yeniden açılma davranışı bu sayaçlardan çıkarılamaz.

Ana sürecin working set'i 19,3 MiB; private bytes 2,7 MiB. Toplam 10 MB hedefi karşılanmış sayılmaz; guardian ve Explorer içindeki payload etkisi ayrıca ölçülmedi. 15 saniyede tek yenileme gözlendi, fakat bu beş dakikalık CPU/idle kabul testi değildir.

Masaüstü kontrolü kullanıcı tarafından Escape ile durdurulduktan sonra başka fare/klavye işlemi yapılmadı. Discord'un mikrofon/kulaklık düğmeleri, autohide döngüsü, karma DPI ve Explorer yeniden başlatılması **Not tested** kalır. Uzak GitHub Actions workflow çalıştırılmadı.

### Son kod incelemesinden sonraki doğrulama

`build.bat` doğrudan çalıştırıldı: yapılandırma, Release derleme, **2/2 CTest**, `dist` kurulumu başarılı. Yeni assertion'lar autohide üst açılma kenarını, boş sonucun generation bilgisini ve tüketilmiş bildirimin tekrar kabul edilmemesini kapsar. Son log [test-results.txt](test-results.txt) içindedir.

Son EXE'nin 15 saniyelik, fare/klavye girdisi kullanmayan smoke testi de normal kapandı: XAML HRESULT `0`, iki background, restore HRESULT `0`, kalan region `0`. Son örnekte 9 yenileme/9 sonuç/19 dirty generation kaydedildi; masaüstü olayları nedeniyle bu değer ilk testten farklıdır. Boşta sürekli sıfır CPU kanıtı değildir. Ana süreç working set **26.464.256 bayt (25,2 MiB)**, private bytes **3.997.696 bayt (3,8 MiB)**: [live-smoke.txt](live-smoke.txt).

`dumpbin` EXE'nin PE32+ AMD64 (`8664`) Windows GUI olduğunu doğruladı. Statik import tablosu yalnız Windows DLL'lerini içeriyor: ADVAPI32, GDI32, SHELL32, USER32, ole32, OLEAUT32, KERNEL32. UIAutomation ve Windows.UI.Xaml işletim sistemi tarafından COM/LoadLibrary üzerinden ayrıca yüklenir; statik import listesinde görünmemeleri kullanılmadıkları anlamına gelmez.

Son hata incelemesinin ayrıntıları ve doğrulama sınırları [REVIEW.md](REVIEW.md) içinde bulunur.

0.1.1 Release derlemesinde aynı iki CTest paketi geçti. Son kısa Explorer testinin sayaçları [0.1.1 çalışma kaydında](live-smoke-0.1.1.txt), yeni bulgular ve test sınırları [inceleme raporunda](REVIEW.md) yer alır.

0.1.3 sürümünde erken Explorer bağlantısı için aday listesinin sınırlı yeniden taranması eklendi. xaml_retry_after_empty_pass karar testi ve iki mevcut paket geçti. Explorer soğuk başlangıç zamanlaması canlı olarak üretilmedi.

## v2 · Windows 11

- All four CTest suites passed locally. The helper compatibility test loads the project DLL in its own process and checks both a new controller and a retry by the current controller.
- During three test-window cycles the active region expanded immediately, settled in about 300 ms and returned to the original bounds after close. Start was opened and closed. Two complete auto-hide cycles were observed on one monitor. Exit removed the applied region.
- Explorer crashed during development around version changes. Windows logged an exception in Windows.UI.Xaml.dll (0xc000027b). The root cause remains uncertain. An alternate helper path was blocked in a live smoke test. The final startup check also rejected an identical helper retained in the running Explorer process. This check was exercised directly without interrupting the active user session.
- The final executable has not been tested from a fresh Windows sign-in. A prior build using the same embedded helper reported two backgrounds and successful restoration. Discord input, mixed DPI and long-term stability remain unverified.

## v2 refresh (2.0.1)

- The reconnect test checks delivery of three distinct session identifiers, event reset and cleanup. The incompatible-helper check still protects the first upgrade from older builds.
- An isolated Windows XAML host used a hidden grid with two named rectangles in place of the shell taskbar. The test payload matched the grid's class. Three consecutive sessions each reported two applied backgrounds and successful restore. The host confirmed both rectangles were visible after teardown.
- The first migration from a helper without reconnect support may require a new Windows session. ClearTaskbar never restarts Explorer itself.

## v2 (2.0.2)

The cross-process test now simulates a previous region returning after suspension. It verifies that newly exposed buttons become clickable, unrelated regions are preserved, and exit restores normal hit testing. All four local suites passed. A 15-second smoke test recorded two XAML backgrounds and successful restoration. The real taskbar was hidden, so visual clipping was not verified in that run.
