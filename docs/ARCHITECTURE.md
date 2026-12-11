# ClearTaskbar: teknik mimari ve araştırma

Bu belge tasarım kararlarını ve bunların dayandığı kaynakları açıklar. Bir Windows sürümünde çalıştığının kanıtı değildir. Çalıştırılmış testler ile henüz denenmemiş senaryolar [TESTING.md](TESTING.md) içinde ayrı tutulur.

## Gerçek click-through

Görsel şeffaflık ve fare girdisi farklı katmanlardır. XAML arka planının alfa değerini sıfırlamak, onu barındıran Explorer penceresinin giriş alanını küçültmez. ClearTaskbar'ın click-through tasarımı, görev çubuğunun top-level penceresine uygulanan bir Win32 pencere bölgesine dayanır:

1. Ana ve ikincil görev çubuğu pencereleri keşfedilir.
2. UI Automation üzerinden görev çubuğundaki etkileşimli kontrollerin güncel fiziksel sınırları okunur.
3. Doğrulanmış kontrol dikdörtgenlerinin birleşiminden bir `HRGN` oluşturulur.
4. Bu bölge `SetWindowRgn` ile ilgili görev çubuğu penceresine uygulanır.
5. Bölge dışında kalan boşluklar hem çizimden hem pencerenin fare hedefleme alanından çıkar.

Tıklama başka pencereye `PostMessage` veya `SendInput` ile yeniden gönderilmez. Windows alttaki gerçek pencereyi hedefler; uygulama simgeleri ve sistem tepsisi ise korunan bölgede kalır. Microsoft'un pencere bölgeleri örneği, bölge dışındaki köşeye tıklamanın alttaki pencereyi etkinleştirdiğini açıklar. [Microsoft: dikdörtgen olmayan pencereler](https://learn.microsoft.com/en-us/archive/msdn-magazine/2000/october/c-q-a-sizing-windows-for-text-strings-creating-nonrectangular-windows-activating-an-open-document)

`SetWindowRgn` hem görsel hem giriş alanını keser. Bu nedenle yanlış ölçüm, simgelerin kesilmesine veya kaybolmasına neden olabilir. Ölçüm belirsiz olduğunda küçük bir bölgeyi tahmin etmek yerine ClearTaskbar'ın kesmesini kaldırıp normal görev çubuğunu korumak gerekir. Sistem tepsisi veya gerekli kontroller bulunamıyorsa tam click-through başarıyla uygulanmış sayılmaz.

## Süreçler ve sınırlar

Tasarım üç sorumluluğu ayırır:

- **Ana EXE:** sistem tepsisi menüsü, ayarlar, Explorer keşfi, pencere bölgesi yönetimi ve yaşam döngüsü.
- **UIA işçisi:** pencere sahibi olmayan ayrı bir COM MTA thread üzerinde keşif ve UI Automation olayları. Ana menü thread'i senkron UIA çağrısını beklememelidir.
- **Koruyucu süreç:** aynı EXE'nin ayrı çalışma modu. Ana sürecin sona ermesini bir süreç handle'ı üzerinden bekler ve hâlâ bu oturuma ait olan değiştirilmiş pencere bölgelerini geri alır.

Tam XAML şeffaflığı için ayrıca küçük bir native payload DLL tasarlanmıştır. Dağıtılan EXE bu DLL'yi kaynak olarak taşır ve çalışma sırasında kullanıcıya ait bir konuma çıkarır. Dolayısıyla **dağıtım tek EXE'dir; çalışma anında yalnız bir dosya veya yalnız bir süreç olduğu anlamına gelmez.** Payload Explorer'ın XAML thread'inde arka plan ve kenarlık özelliklerini değiştirir; bağımlılık paketleri veya sistem dosyası değişikliği gerektirmez.

Payload çözümlenemediğinde veya ilgili XAML öğeleri bulunamadığında bu durum şeffaflığın uygulanamadığı şeklinde bildirilmelidir. Click-through ve görsel şeffaflığın başarı durumları birbirinin yerine kullanılmamalıdır.

## Windows 11 görev çubuğu

Modern Windows 11 görev çubuğunun görsel içeriği Explorer içindeki XAML adalarında bulunur. Win32 çocuk pencere ağacı uygulama simgelerinin tüm güncel sınırlarını doğrudan vermez. `Shell_TrayWnd`, `Shell_SecondaryTrayWnd`, XAML sınıf adları ve görsel ağaç şekli Microsoft tarafından sabit bir görev çubuğu eklenti sözleşmesi olarak sunulmaz. Bunlar sürüm bağımlı keşif bilgileri olarak ele alınmalıdır.

TranslucentTB'nin resmi kaynaklarında modern görev çubuğu görünümü, ExplorerTAP tarafından XAML background `Fill` özelliği değiştirilerek uygulanır. Orijinal brush saklanır ve geri yükleme yolu bulunur. Eski accent/composition yöntemiyle XAML brush yönetimi ayrı yollardır. Bu nedenle `SetWindowCompositionAttribute` çağrısının başarılı dönmesi güncel Windows 11'de tam şeffaflığın kanıtı değildir. [TranslucentTB: appearance service](https://github.com/TranslucentTB/TranslucentTB/blob/release/ExplorerTAP/taskbarappearanceservice.cpp), [taskbar worker](https://github.com/TranslucentTB/TranslucentTB/blob/release/TranslucentTB/taskbar/taskbarattributeworker.cpp)

Güncel Windows 11 Taskbar Styler kaynağında `clickThroughTaskbar` seçeneği bulunur. XAML yerleşiminden ölçülen bölgeler top-level görev çubuğuna `SetWindowRgn` ile uygulanır; `LayoutUpdated` ve pencere konumu değişimleri izlenir. Explorer'ın autohide/tablet geçişlerinde bölgeyi yeniden yazması ayrıca ele alınır. Bu, pencere bölgesi yönteminin güncel bir uygulamadaki doğrudan örneğidir; ClearTaskbar bu GPL kaynak kodunu içermez. [Windhawk: resmi mod kaynağı](https://github.com/ramensoftware/windhawk-mods/blob/main/mods/windows-11-taskbar-styler.wh.cpp), [click-through özelliği kaydı](https://github.com/ramensoftware/windows-11-taskbar-styling-guide/issues/547)

## UI Automation ve koordinatlar

UIA `BoundingRectangle`, XAML erişilebilirlik sağlayıcısının yayımladığı gerçek kontrol sınırlarını verir. Dekoratif XAML öğelerinin tamamının UIA ağacında bulunacağı varsayılmaz. Sadece erişilebilirlik ağacı üzerinden bütün görsel ağaca erişildiği iddia edilmez.

UIA koordinatları fiziksel ekran pikselleridir; bunlara ikinci kez DPI ölçeği uygulanmaz. Süreç Per-Monitor V2 farkındalığıyla çalışmalı, ekran koordinatları ilgili görev çubuğunun fiziksel pencere koordinatlarına çevrilmelidir. Negatif monitör koordinatları geçerlidir. Bölge koordinatları client alanına değil pencere başlangıcına göre hesaplanır; sağdan sola pencere düzeni ayrıca değerlendirilmelidir. [Microsoft: UIA ekran ölçeklendirme](https://learn.microsoft.com/en-us/windows/win32/winauto/uiauto-screenscaling), [SetWindowRgn sözleşmesi](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-setwindowrgn)

Kontrollerin bulunması, olay kaydı ve olay kaydının kaldırılması aynı MTA işçisinin sorumluluğudur. UIA nesneleri thread'ler arasında gelişigüzel taşınmaz. Yapısal değişiklikler ve sınır değişiklikleri kısa süreli birleştirilerek tek yeni ölçüm oluşturulur. Explorer yaşam döngüsü, gösterme/gizleme ve konum değişimi olayları ek yenileme nedenleridir. Sürekli yüksek frekanslı tarama tasarımın parçası değildir. [Microsoft: UIA thread kuralları](https://learn.microsoft.com/en-us/windows/win32/winauto/uiauto-threading), [StructureChanged kaydı](https://learn.microsoft.com/en-us/windows/win32/api/uiautomationclient/nf-uiautomationclient-iuiautomation-addstructurechangedeventhandler)

UIA sağlayıcısı zaman aşımına uğradığında, Explorer yeniden kurulurken boş/eksik ağaç döndürdüğünde veya geometri doğrulaması başarısız olduğunda giriş alanı daraltılmaz. Mevcut uygulama kesmesi geri alınır. Bu, geçici olarak click-through kaybını görev çubuğu denetimlerinin kaybına tercih eden kararlılık kararıdır. Yeni bir olay veya sınırlı yeniden deneme başarılı ölçüm getirirse özellik tekrar uygulanabilir.

## Otomatik gizleme ve pencere bölgelerinin sahipliği

Windows'un otomatik gizleme ayarı değiştirilmez. `SHAppBarMessage` ile autohide durumu okunabilir; çoklu monitör için `ABM_GETAUTOHIDEBAREX` monitör bazında sorgulama sağlar. Görev çubuğunun kendi açılma, kapanma ve kenar tetikleme davranışı Explorer'a aittir. [Microsoft: appbar mesajları](https://learn.microsoft.com/en-us/windows/win32/api/shellapi/nf-shellapi-shappbarmessage)

Explorer gizleme, tablet modu veya görüntü düzeni değişiminde kendi `HRGN` değerini uygulayabilir. ClearTaskbar'ın son uyguladığı bölgeyle eşleşmeyen özel bir bölge körlemesine ezilmemelidir. Gizlenmiş veya henüz ölçülemeyen görev çubuğunda kesme kaldırılarak yerel açılma alanı korunur. Görünür hâle geldiğinde sınırlar yeniden ölçülür. Açılış animasyonu sırasında kısa süreli tam genişlik veya click-through gecikmesi ayrı bir test konusudur; başarılı varsayılmaz.

Başarılı `SetWindowRgn` çağrısı verilen region handle'ının sahipliğini Windows'a geçirir. Hata durumunda handle uygulama tarafından bırakılır. Geri yükleme için orijinal bölgenin bağımsız kopyası tutulmalı, artık başka bir pencereye ait olabilecek eski HWND üzerinde işlem yapılmamalıdır. Sınıf, Explorer süreç kimliği ve pencere yaşam döngüsü kontrolü bu nedenle önemlidir.

Normal çıkışta olaylar durdurulur, bölge ve XAML görünümü geri yüklenir, tepsi simgesi kaldırılır. Koruyucu süreç ani ana süreç sonlanmasına karşı bölge kurtarma sağlar. Bir Explorer çökmesi, zorla sistem kapatma veya işletim sistemi hatası sırasında kesin geri yükleme garantisi verilemez; bunlar test ve sınır kaydı gerektirir.

## Neden diğer yöntemler temel çözüm değil?

| Yöntem | Sınırlama |
| --- | --- |
| Yalnız alfa/arka plan brush değişimi | Pencerenin fare giriş alanını kaldırmaz. |
| `WS_EX_TRANSPARENT` | Belgelenmiş davranışı aynı thread'deki alt sibling pencerelerin çizim sırasıyla ilgilidir; seçili boşluklar için bağımsız bir giriş maskesi değildir. |
| `WM_NCHITTEST` / `HTTRANSPARENT` | Belgelenmiş geçiş aynı thread içindeki pencerelerle sınırlıdır. Başka süreçteki Discord'a genel geçiş çözümü olarak kullanılamaz. |
| Tüm taskbar'a layered/transparent style | Uygulama simgeleri ile saat ve tepsinin girdisini de kaybettirebilir; hedeflenen kısmi davranış değildir. |
| XAML `IsHitTestVisible` | XAML ağacı içindeki hit-testing'i değiştirir; Explorer'ın top-level HWND alanını tek başına ortadan kaldırmaz. Bu, katmanların ayrımına dayanan tasarım çıkarımıdır. |
| Tıklamayı yakalayıp yeniden göndermek | Basma/bırakma, sürükleme, wheel, capture ve süreç yetkileriyle ilgili farklı davranışlar üretir; doğal Windows hedeflemesinin yerine geçmez. |
| `SetWindowRgn` | Gerçek boşluk sağlar ama aynı zamanda çizerken keser; kontrol sınırları eksiksiz ve güncel olmalıdır. |

[Microsoft: extended window styles](https://learn.microsoft.com/en-us/windows/win32/winmsg/extended-window-styles), [mouse input ve hit-testing](https://learn.microsoft.com/en-gb/windows/win32/inputdev/about-mouse-input)

## Belgeli API'ler ve uyumluluk riski

UIA, `SetWindowRgn`, WinEvent, appbar sorguları, DPI ve tray API'leri Windows'un belgeli API'leridir. Bununla birlikte bu API'leri Explorer görev çubuğunu değiştirmek için birleştirmek, Microsoft'un desteklediği bir görev çubuğu eklenti modeli değildir.

XAML Diagnostics giriş noktaları ve tanılama arayüzleri bulunsa da Explorer'a bağlanma uç noktaları, görev çubuğu öğe adları ve beklenen ağaç yapısı sürüm bağımlıdır. Payload'ın gerekli olmasının nedeni, başka süreçteki XAML brush'larını Win32/UIA üzerinden doğrudan ve genel olarak ayarlayan belgeli bir görev çubuğu API'sinin bulunmamasıdır. Yeni Windows güncellemelerinde öğeler bulunamadığında özellik uygulanmamalı; hatalı ağacı zorla değiştirmek yerine normal görünüm korunmalıdır. Başka XAML tanılama tüketicileriyle eşzamanlı kullanım ayrı bir uyumluluk testidir.

## Çalışma alanı sınırı

Click-through, uygulama pencerelerini görev çubuğunun arkasına genişletmez. Otomatik gizleme kapalıyken standart büyütülmüş pencereler Windows çalışma alanını kullanır ve görev çubuğunun üstünde biter. Bu durumda boşluktan tıklanan hedef uygulama yerine masaüstü olabilir; bu, bölge yönteminin başarısızlığı değildir.

Discord'un alt kontrollerine ulaşma testi için kontrollerin gerçekten taskbar'ın arkasında bulunduğu doğrulanmalıdır. Windows'un mevcut otomatik gizleme modu veya elle konumlandırılmış bir pencere bu senaryoyu oluşturabilir. ClearTaskbar çalışma alanını yapay olarak değiştirmemelidir.

## Lisans ve kaynak yaklaşımı

ClearTaskbar için hedef lisans MIT'dir. TranslucentTB ve Windhawk Taskbar Styler kaynakları araştırma ve davranış karşılaştırması için incelenmiştir; uygulama bağımsız yazılmalıdır. GPL kodu kopyalanır veya türetilirse yalnız MIT etiketi eklemek yeterli değildir ve dağıtımın lisans düzeni yeniden değerlendirilmelidir. İncelenen upstream projelere bağlantı vermek, onların kodunu MIT olarak yeniden lisanslamak anlamına gelmez.

[TranslucentTB GPLv3](https://github.com/TranslucentTB/TranslucentTB/blob/release/LICENSE.md), [Taskbar Styler GPLv3 bildirimi](https://github.com/ramensoftware/windhawk-mods/blob/main/mods/windows-11-taskbar-styler.wh.cpp)

## Performansın doğrulanması

Boştayken bekleyen thread'ler, olay birleştirme ve yalnız değişen region'ı uygulama düşük işlemci tüketimini hedefler. 10 MB hedefi ölçülmeden başarı sayılmaz. Ölçüm ana EXE, koruyucu süreç ve Explorer'a eklenen payload etkisini ayrı göstermelidir; yalnız EXE dosya boyutu veya yalnız ana sürecin private working set'i toplam RAM tüketimi değildir. UIAutomationCore ve COM yükü makineye, Explorer durumuna ve Windows sürümüne göre değişebilir.
