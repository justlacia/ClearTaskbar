# ClearTaskbar

[English](README.md) · **Türkçe**

Bu uygulamayı OLED ekranında Windows görev çubuğunu otomatik gizleyenler ve saydam bir görev çubuğunun görünümünü sevenler için yaptım. Görev çubuğu açıldığında simgelerin arasındaki görünmez boşluklar arkadaki pencerenin fare tıklamalarını yakalayabiliyor. ClearTaskbar bu boşluklarda tıklamanın alttaki pencereye ulaşmasını amaçlar. Örneğin Discord’un mikrofon düğmesi böyle bir boşluğun arkasında kalabilir.

[Windows için indir](https://github.com/justlacia/ClearTaskbar/releases/latest)

Windows 11 için C++20/Win32 görev çubuğu özelleştiricisi. MIT lisanslıdır; Electron, WebView2, .NET veya indirilen runtime gerektirmez. v2’de uygulama açılıp kapanırken simgelerin hareket alanı kısa süreliğine genişler. Bu sırada simgelere bitişik küçük boşluklar tıklamaları yakalayabilir.

## Gerçekte ne yapıyor?

UI Automation ile erişilebilir görev çubuğu kontrollerinin fiziksel sınırlarını okur. Bu dikdörtgenlerin birleşimini görev çubuğunun `SetWindowRgn` bölgesi yapar. Boşluklar pencerenin fare hedefleme alanından çıkar; tıklama yeniden gönderilmez. Simge alanları korunur. Ölçüm eksik veya belirsizse kesme kaldırılır.

Görsel şeffaflık ayrı uygulanır: EXE içine gömülü native XAML Diagnostics DLL, Explorer'da yalnız tanınan `Taskbar.TaskbarFrame` altındaki `BackgroundFill` / `BackgroundStroke` dikdörtgenlerini `Visibility::Collapsed` ile gizler. Önceki değerleri saklar ve kapatırken geri yükler. Microsoft'un belgeli tanılama arayüzlerini kullanır; görev çubuğu sınıf/öğe adları ile bağlantı uç noktaları **belgelenmiş bir uyumluluk sözleşmesi değildir**.

## Doğrulama durumu

- MSVC 19.44, Windows SDK 10.0.26100.0 ile Release derlendi.
- Otomatik testlerde farklı süreçlerdeki pencereler arasında `WindowFromPoint` hedeflemesi, simge bölgelerinin korunması ve bölge geri yüklemesi geçti. Bu test fiziksel fare tıklaması değildir.
- Native UIA testinde kontrol ekleme, fiziksel koordinatlar, geçersiz pencere ve belirsiz geometri reddi geçti.
- Windows 11 build 26300.9974 üzerinde 15 saniyelik çalışma testinde XAML bağlantısı başarılı oldu; iki arka plan öğesi değiştirildi ve geri yükleme onayı alındı. Görev çubuğu otomatik gizlenmiş olduğundan bu testte giriş bölgesi uygulanmadı.
- İki kısa testte ana süreç working set'i **19,3–25,2 MiB**, private bytes **2,7–3,8 MiB** ölçüldü. 0.1.0 sürümünün son ölçümü 26.464.256 bayt working set ve 3.997.696 bayt private bytes oldu. **Toplam RAM'in 10 MB altında olduğu hedefi sağlanmış sayılmaz.** Koruma süreci ve Explorer içindeki ek yük bu ana süreç ölçümüne dahil değildir.
- Discord'da gerçek tıklama, açılır görev çubuğunun tekrarlı davranışı, Explorer yeniden başlatma, çoklu monitör / karma DPI ve tüm görünür simgelerin korunması henüz doğrulanmadı. Beş dakikalık idle CPU ölçümü yapılmadı.

Tam test kaydı ve kalan kabul senaryoları: [docs/TESTING.md](docs/TESTING.md). Mimari, kaynak araştırması ve lisans yaklaşımı: [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md). Hata incelemesi, düzeltmeler ve Rust karşılaştırması: [docs/REVIEW.md](docs/REVIEW.md).

## Kullanım

v2’yi açmadan önce eski uygulamayı tepsi menüsünden Exit ile kapatın. Explorer çıkıştan sonra XAML bileşenini bellekte tutarsa aynı sürümü yeniden açtığınızda bile şeffaflık sonraki Windows oturumuna veya Explorer yeniden başlayana kadar bekler. Boşluklardan tıklama çalışmaya devam edebilir. Ayarları uygulamadan çıkmadan tepsi menüsünden değiştirebilirsiniz. Tepsi simgesinin ipucu bu durumu gösterir.

1. `ClearTaskbar.exe` dosyasını yazılabilir, kalıcı bir klasöre (örneğin Belgelerim) koyun. Yönetici olarak çalıştırmayın.
2. Normal şekilde başlatın. Ana pencere açılmaz; sistem tepsisindeki ClearTaskbar simgesine sağ tıklayın. Simge gizli simgeler bölümünde olabilir.
3. Menü:
   - **Enable transparency:** XAML arka plan şeffaflığı isteğini açar/kapatır.
   - **Enable click-through:** kontrol bölgelerine göre boşlukları geçirgen yapar.
   - **Start with Windows:** yalnız kullanıcıya ait `HKCU\Software\Microsoft\Windows\CurrentVersion\Run\ClearTaskbar` girdisini yönetir. Varsayılan olarak kapalıdır.
   - **Restore defaults:** Windows görünümünü ve giriş alanını geri getirir, iki özelliği ve başlangıç girdisini kapatır.
   - **Exit:** çalışma sırasında uygulanan bölge ve XAML değişikliklerini geri alıp çıkar. Seçilen tercihler ve kullanıcı tarafından etkinleştirilmiş başlangıç girdisi sonraki oturum için saklanır.

İlk çalıştırmada şeffaflık ve click-through istenir. İşaretli menü seçeneği kullanıcı tercihini gösterir; o anda başarı garantisi değildir. Simgenin ipucu, bekleyen veya kullanılamayan durumu bildirir. Ayarlar EXE'nin yanındaki `ClearTaskbar.ini` dosyasında tutulur. Başlangıç açıkken EXE'yi taşırsanız yeni konumda seçeneği yeniden etkinleştirin.

Başka görev çubuğu/XAML özelleştiricileriyle birlikte kullanım doğrulanmamıştır. TranslucentTB ve Windhawk aynı XAML tanılama bağlantısını kullanabilir; aynı anda çalıştırılması önerilmez.

## Otomatik gizleme ve sınırlar

Windows'un otomatik gizleme ayarı ve çalışma alanı değiştirilmez. Gizli veya hareket eden görev çubuğunda uygulamanın kesmesi kaldırılır. Otomatik gizleme açıkken üst ve alt kenardaki **2 fiziksel piksellik etkinleştirme şeritleri** korunur; bu şeritler click-through değildir. Üst şerit, HWND ekranın altına kayarken ekranda kalan açılma alanının kaybolmasını önler. Boşluk üzerine gelince Windows'un görev çubuğunu gizlemesi mümkündür. Gerçek açılma/kapanma döngüsü ayrıca test edilmelidir.

Sistem tepsisi denetimlerini kaybetmemek için varsa native `TrayNotifyWnd` bütün olarak korunur; **tepsi içindeki küçük boşluklar geçirgen değildir**. Bilinmeyen küçük custom kontroller de temkinli biçimde korunur. UIA'nın yayımlamadığı öğelerde tahmin yapılmaz. Bölge kesmesi, simge kutusu dışındaki dekoratif gölge veya animasyonları da kesebilir.

Otomatik gizleme kapalıyken büyütülmüş uygulama genellikle görev çubuğunun üstünde biter. ClearTaskbar uygulamayı görev çubuğunun arkasına genişletmez. Discord'un alt denetimlerinin gerçekten görev çubuğu arkasında olması gerekir.

Her monitör ayrı keşfedilir; fiziksel koordinatlar tekrar DPI ile çarpılmaz. Bu uygulama yolu vardır, fakat fiziksel çoklu monitör doğrulaması yapılmamıştır. En fazla 16 görev çubuğu kurtarma kaydı desteklenir; kapasite aşılınca yeni kesme uygulanmaz.

## Tek EXE, yaşam döngüsü ve geri yükleme

Dağıtım için yalnız EXE gerekir. Çalışırken aynı EXE'nin bir koruma süreci başlatılır; ana sürecin sona ermesini işletim sistemi olayıyla bekler. Kurtarma kayıtları atomik çift tamponla yayımlanır ve başkasının sonradan değiştirdiği bölge ezilmez. Sistem dosyaları değiştirilmez.

XAML DLL çalışma sırasında `%TEMP%\ClearTaskbar-Xaml-{içerik-kodu}\ClearTaskbar.Xaml.dll` konumuna çıkarılır. Windows tanılama altyapısı DLL'yi Explorer içinde yüklü tutabilir. Bu durumda görsel değişiklikler geri alınsa da **DLL belleği ve geçici dosya Explorer kapanana kadar kalabilir**. Uygulama çıkışta silmeyi dener; Explorer'ı zorla kapatmaz. Dolayısıyla sıfır geçici dosya veya tamamen boşaltılan Explorer modülü garantisi yoktur.

Donmuş Explorer veya işletim sistemi arızası halinde tüm geri yüklemeler garanti edilemez. XAML geri yükleme beklemesi 3 saniye ile sınırlıdır. Normal kurtarma için önce menüden Exit veya aşağıdaki `--exit` komutunu kullanın; gerekirse Windows'un kendi Explorer yeniden başlatma işlemi normal görev çubuğunu yeniden oluşturur.

## Derleme

Gerekenler: Visual Studio 2022 Build Tools, **Desktop development with C++**, AMD64 MSVC, Windows SDK (26100 ile test edildi), CMake 3.24+. Windows SDK içindeki C++/WinRT başlıkları kullanılır; NuGet paketi yoktur. CMake/MSBuild bir derleme aracıdır; EXE .NET uygulaması değildir.

```bat
build.bat
```

Script derler, CTest testlerini çalıştırır ve `dist\ClearTaskbar.exe` oluşturur. Elle:

```bat
cmake -S . -B build -G "Visual Studio 17 2022" -A x64 -DBUILD_TESTING=ON
cmake --build build --config Release -- /m:1 /nr:false
ctest --test-dir build -C Release --output-on-failure
cmake --install build --config Release --prefix dist
```

MSVC runtime statik bağlanır (`/MT`); VC Redistributable kurulumu gerekmez. `.github/workflows/build.yml` aynı derleme/test/paketleme akışını tanımlar. Workflow dosyası hazırdır; uzak GitHub Actions çalışması bu teslimatta yürütülmemiştir. EXE kod imzalı değildir.

## Tanılama

```bat
ClearTaskbar.exe --diagnose "C:\path\diagnostics.txt"
ClearTaskbar.exe --smoke-test "C:\path\smoke.txt"
ClearTaskbar.exe --exit
```

`--diagnose` salt okunur bir UIA/bölge raporu yazar ve çıkar. `--smoke-test` mevcut tercihlerle özellikleri **15 saniye çalıştırır**, çalışma sayaçlarını/belleği raporlar ve geri yükleyip çıkar. Bu, fiziksel tıklama testi değildir. Çalışan normal örneğe ek bir smoke test başlatılmaz. `--exit` aynı kullanıcı oturumundaki çalışan örneğe normal kapanma isteği yollar. Bu seçenekler için konsol penceresi açılmaz.

## Lisans

MIT, bkz. [LICENSE](LICENSE). TranslucentTB ve Windhawk Taskbar Styler GPLv3 kaynakları teknik araştırma için incelendi; kaynakları kopyalanmadı ve paketlenmedi. ClearTaskbar kaynaklarının tamamı bu depodadır. Windows işletim sistemi/SDK bileşenleri kendi lisanslarıyla kullanılır.
