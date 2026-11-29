# AGENTS.md — Navigator v0.2.0 Çoklu Ajan Geliştirme Planı

Bu doküman; **Navigator** (`v0.1.0` -> `v0.2.0`) geliştirme döngüsünde **Gemini Modelleri**, **Claude Code** ve **Cursor** ajanlarının GitHub üzerinde birbirleriyle çakışmadan, paralel dallarda çalışabilmesi için görev paylaşımını, dalga sırasını, dosya sahipliğini, kalite kapılarını ve birleştirme protokolünü tanımlar.

---

## 1. Proje Özeti ve `v0.2.0` Hedefi

- **Depo:** `https://github.com/kaptanoguz/Navigator` (Ana dal: `main`, son yayın etiketi: `v0.1.0`)
- **Teknoloji Yığını:**
  - C++20 / C++23 (`CMAKE_CXX_STANDARD 23`, `cxx_std_20` public header sözleşmesi)
  - CMake + Ninja preset'leri (`dev`, `release`, `tidy`, `vcpkg` — `CMakePresets.json`)
  - SDL3 + özel immediate-mode UI (`src/ui/render/renderer.hpp` / `SDL_Renderer`)
  - Metin çizimi: FreeType + HarfBuzz + Fontconfig
  - Test ve kalite: Catch2 v3, `clang-format-18`, `clang-tidy-18`
  - **Kısıtlar:** UI katmanında Qt veya gtkmm **yasaktır**. `.github/workflows/ci.yml` içindeki `APT_BUILD_DEPS` dışına yeni sistem/apt bağımlılığı eklenmez (örn. özet/hash hesaplamaları için OpenSSL/libssl eklenmeyecek, saf C++20 ile yazılacaktır).
- **Birincil Hedef Platform:** Linux (Ubuntu 24.04 / Linux Mint 22+, Wayland birincil, X11 ikincil/fallback), tam **İngilizce (EN) + Türkçe (TR)** arayüz.
- **Referans İlham:** [`gelenmedya/rustyfiles`](https://github.com/gelenmedya/rustyfiles). RustyFiles'ın güçlü özellik seti ve modern Fluent/Soft-Glass görsel dili Linux yerel mimarisine idiomatik biçimde uyarlanır; Windows'a özgü API'ler veya üçüncü parti tescilli varlıklar/kodlar kopyalanmaz.
- **Koordinatör & Final Birleştirici:** **Antigravity (Gemini)** — Wave 0 sözleşmelerini dondurur, Wave 1 ve Wave 2 PR'larını inceler, Checkpoint #1 ve Final Entegrasyonu (`Wave 3`) yönetir.

---

## 2. Mevcut Durum Analizi: Sağ Tık Menüsü Neden Eksik?

`v0.1.0` kod tabanında yapılan doğrudan incelemede şu kök nedenler tespit edilmiştir:

1. **Altyapı Var Ama Fareyle Bağlı Değil:**
   - `src/ui/menu/context_menu_view.hpp` / `src/ui/menu/context_menu_view.cpp` (`ContextMenuOverlay`) ve `src/ui/menu/menu_model.cpp` (`menu::build`, `menu::arrange`, `menu::filter`) zaten mevcuttur.
   - `src/ui/shell/app.cpp:1342` satırında `SDL_EVENT_MOUSE_BUTTON_DOWN` olayında `SDL_BUTTON_RIGHT` için `pointer.right_pressed = true` bayrağı set edilmektedir.
   - **Ancak** `App::Impl::open_context_menu_at()` (`src/ui/shell/app.cpp:3330`) **YALNIZCA** klavye komutu olan `CommandId::ShowContextMenu` (`Shift+F10` / `Menu` tuşu) üzerinden çağrılmaktadır.
2. **Görünüm Dosyalarında `ptr.right_pressed` İşlenmiyor:**
   - Aşağıdaki görünümlerin hiçbirinde `ptr.right_pressed` kontrolü yoktur; dolayısıyla dosya/klasör satırlarına, boş alana, breadcrumb çubuğuna veya çöp kutusuna sağ tıklandığında menü açılmaz:
     - `src/ui/browser/browser_view.cpp` (Details görünümü)
     - `src/ui/browser/browser_modes_view.cpp` (Icons, List, Tree, Miller Columns görünümleri)
     - `src/ui/browser/browser_chrome.cpp` (Breadcrumb / adres çubuğu alanı)
     - `src/ui/trash/trash_view.cpp` (Çöp Kutusu görünümü)
3. **Eski Parçalı Menüler Birleşik Değil:**
   - `src/ui/workspace/workspace_view.cpp:754` (sekme sağ tıkı -> `open_tab_menu`) ve `src/ui/sidebar/sidebar_view.cpp:632` (kenar çubuğu sağ tıkı -> `Intent::Kind::SidebarMenu` -> `src/ui/shell/app.cpp:2143` `sidebar_menu`) hâlâ Faz 3/4 döneminden kalma eski sade açılır menüleri (`view.open_menu`) kullanmaktadır ve birleşik `ContextMenuOverlay` ile arama/pin/ikon/hızlı-eylem desteğine sahip değildir.

---

## 3. RustyFiles Özellik ve Görünüm Kıyaslaması (`v0.2.0` Kapsamı)

| Durum | Özellik / Alan | `v0.2.0` Yaklaşımı |
|---|---|---|
| **v0.1.0'da Var (Koru, Bozma)** | Bölünmüş paneller & sekmeler, 5 görünüm modu (Details/Icons/List/Tree/Miller Columns), canlı zoom, gruplandırma, anlık filtreleme, alt klasör düzleştirme (`Ctrl+E`), isim indeksi, içerik arama (`Ctrl+Shift+G`), Inspector (`Space`), kopyala/taşı/çöp/undo/redo (`Ctrl+Z`/`Ctrl+Y`), Toplu Yeniden Adlandırma (`Shift+F2`), `libarchive` arşiv içi gezinme + `ArchiveExtractHere`, Komut Paleti (`Ctrl+Shift+P`), özelleştirilebilir kısayollar + tuş dizileri, EN/TR i18n, C ABI eklentiler, GVfs bağlamaları (MTP/SMB/SFTP), Git durum rozetleri | Mevcut tüm sözleşmeler ve testler korunur; regresyon kabul edilmez. |
| **v0.2.0'da Eklenecek #1** | **Fluent + Aranabilir Sağ Tık Menüsü (Her Yerde)** | Üstte Quick Action ikon şeridi (Kes, Kopyala, Yapıştır, Yeniden Adlandır, Çoğalt, Çöp, Özellikler), satır ikonları, işaretli toggle'lar, kademeli alt menüler (`Birlikte Aç`, `Yeni`, `Görünüm`, `Sırala`, `Gruplandır`, `Etiketler`, `Sıkıştır`), tüm 5 görünüm + arka plan + sekme + sekme çubuğu + kenar çubuğu + breadcrumb + Çöp Kutusu sağ tık bağlama. Navigator'ın mevcut type-ahead arama, pin ve `M1`–`M7` yıkıcı güvenlik kuralları (`include/navigator/menu.hpp`) korunur. |
| **v0.2.0'da Eklenecek #2** | **Renkli Etiketler (Color Tags)** | 7 varsayılan renk + özel etiket ekleme/düzenleme/silme (`tags.json`), liste/ızgara satırlarında renkli noktalar, kenar çubuğunda Etiketler bölümü ve filtreleme, sağ tık alt menüsü. |
| **v0.2.0'da Eklenecek #3** | **Raf / Staging Shelf** | Farklı klasörlerden öğe toplama sepeti; açılır/kapanır Shelf şeridi/paneli ve "Buraya Kopyala / Buraya Taşı / Sıkıştır / Kaldır / Temizle" eylemleri. |
| **v0.2.0'da Eklenecek #4** | **Disk Kullanımı & Etkileşimli Squarified Treemap + İsteğe Bağlı Klasör Boyutu** | Çok iş parçacıklı, inode (hardlink) tekilleştirmeli, `std::stop_token` ile iptal edilebilir tarayıcı + tıklanarak derine inilen Treemap sekmesi + en büyükten küçüğe boyut listesi. |
| **v0.2.0'da Eklenecek #5** | **Özellikler ve Dosya Özetleri (Properties & Hashes — `Alt+Enter`)** | Sekmeli panel: **Genel** (bilgi, sembolik bağ hedefi, etiketler), **İzinler** (POSIX `rwx` matrisi + sekizlik `chmod` + sahip/grup + `/proc/*/fd` üzerinden dosyayı açık tutan programlar), **Özetler/Hashes** (CRC32, MD5, SHA-1, SHA-256, SHA-512 asenkron ilerleme + iptal + kopyala + yapıştır-karşılaştır yeşil/kırmızı doğrulama). |
| **v0.2.0'da Eklenecek #6** | **Arşiv Oluşturma & Akıllı Çıkarma** | `.zip`, `.tar.zst`, `.tar.gz`, `.7z` oluşturma (ilerleme + iptal) ve tek-kök algılayarak çöp klasör yaratmayan akıllı "Alt klasöre çıkar". |
| **v0.2.0'da Eklenecek #7** | **Klasör Takma Adları (`@alias`) & Adres Çubuğu Komutları** | Adres çubuğu ve GoTo içinde `@proje/src` çözümleme ve tamamlama; girilen metin mevcut bir yol değilse `code .`, `kitty` gibi komutları aktif klasörde güvenli `fork/exec` ile çalıştırma (Ayarlar'dan kapatılabilir, asla `sh -c` kullanılmaz). |
| **v0.2.0'da Eklenecek #8** | **Klasör Düzenleyici (Folder Organizer)** | Klasör bazlı kurallar (ad/joker/uzantı/tür/boyut/yaş -> Taşı / `{year}/{month}/{kind}` şablonuna taşı / Yeniden adlandır / Çöpe at). Uygulama öncesi zorunlu kuru çalışma önizlemesi (Dry-Run Preview) ve `IOperationQueue` üzerinden %100 Geri Alınabilir (Undo) uygulama. |
| **v0.2.0'da Eklenecek #9** | **Ek Hızlı Dosya Eylemleri** | Çoğalt (`Ctrl+Alt+D`), Yeni Dosya şablonları (Boş / `.txt` / `.md` / `.sh`), Seçimle Klasör Oluştur (tek adımda geri alınabilir), Sembolik Bağ Oluştur, Panodaki Metin/Görseli Dosya Olarak Yapıştır, Görsel Döndür (CW/CCW), Masaüstü Duvar Kağıdı Yap (GNOME / Cinnamon / KDE / XFCE). |
| **v0.2.0'da Eklenecek #10** | **Modern Görünüm Yenilemesi (RustyFiles Fluent + Soft-Glass Estetiği)** | Rafine Dark & Light paletler; yeni yerleşik **OLED Black**, **Nord**, **Catppuccin Mocha**, **Warm Slate** temaları; özel vurgu (accent) rengi + masaüstü vurgu rengi algılama; arka plan stili (`Solid` / `Soft Tint` / `Glass Wash`); Lucide esinli modern vektör ikon seti + çift tonlu geliştirilmiş klasör/dosya glifleri; tema klasöründen özel ikon paketi yükleme (`~/.config/navigator/themes/<name>/icons/`); açılıp kapanabilir üst **Komut Çubuğu (Command Bar)**; görsel tema kartlı yeni **Ayarlar › Görünüm** + yerleşik **Hız Testi (Speed Test)** sekmesi. |
| **Kapsam Dışı (`v0.2.0`'da YAPMA)** | Windows / `v0.3.0` İşleri | Windows Taskbar/Dock değişimi, Windows Open/Save dialog hook, Windows Masaüstü katmanı, HyperDownload harici torrent aracı ve Ferry P2P ağ transferi (`v0.3.0` için ayrılmıştır). |

---

## 4. Dalga Sıralaması ve Koordinasyon Akışı

Paralel geliştirmede `CMakeLists.txt`, public headerlar, `i18n.cpp` ve `app.cpp` üzerinde merge çakışması yaşamamak için iş **4 dalga** halinde ilerler:

```text
  [Wave 0] Gemini (Antigravity) -> feat/v0.2-contracts -> PR & Merge to main
      │
      ├──► [Wave 1] Gemini      -> feat/gemini-context-menu      ──┐
      ├──► [Wave 1] Claude Code -> feat/claude-core-features     ──┼─► [Checkpoint Merge #1 -> main]
      └──► [Wave 1] Cursor      -> feat/cursor-visual-theme      ──┘
                                                                          │
      ┌───────────────────────────────────────────────────────────────────┘
      │
      ├──► [Wave 2] Claude Code -> feat/claude-ops-platform      ──┐
      ├──► [Wave 2] Cursor      -> feat/cursor-feature-views     ──┼─► [Wave 3] Final Entegrasyon
      └──► [Wave 2] Gemini      -> feat/gemini-browser-enhancements┘      integrate/v0.2-release
                                                                          └─► CI Gates + .deb + v0.2.0
```

### Wave 0 — Sözleşmeler & İskelet (`Gemini` | Dal: `feat/v0.2-contracts`) [SIRALI — İLK MERGE]
> **Kural:** Wave 0 `main` dalına merge edilmeden Wave 1 ajanları başlatılmaz.

1. **Yeni Public Header Sözleşmeleri (`include/navigator/`):**
   - `include/navigator/tags.hpp` — `TagDef`, `TagStore`, varsayılan 7 renk, JSON yükle/kaydet (`tags.json`).
   - `include/navigator/shelf.hpp` — `Shelf` modeli, benzersiz sıralı yol listesi, ekle/çıkar/taşı/güncelle.
   - `include/navigator/disk_usage.hpp` — `DiskNode`, `TreemapRect`, `squarify(...)`, inode tekilleştirmeli `scan_disk_usage(..., std::stop_token)`.
   - `include/navigator/properties.hpp` — `FileProperties`, `PosixMode`, `HashAlgorithm` (`Crc32`, `Md5`, `Sha1`, `Sha256`, `Sha512`), `HashProgress`, `compute_hashes(..., std::stop_token)`, `LockerProcess`, `find_locking_processes`.
   - `include/navigator/organizer.hpp` — `RuleCondition`, `RuleAction`, `OrganizerRule`, `PlanStep`, `dry_run_plan(...)`, template değişkenleri (`{name}`, `{ext}`, `{kind}`, `{year}`, `{month}`, `{day}`).
   - `include/navigator/aliases.hpp` — `AliasStore`, `@alias/alt/yol` çözümleme ve tamamlama.
2. **Mevcut Public Header Genişletmeleri:**
   - `include/navigator/commands.hpp` — Yeni `CommandId` değerleri (sağ tık quick/alt-menü eylemleri, etiketler, shelf, disk kullanımı, özellikler/hashes, arşiv oluşturma/akıllı çıkarma, düzenleyici, çoğalt, yeni dosya şablonları, duvar kağıdı, görsel döndür, komut çubuğu, hız testi, tema geçişleri).
   - `include/navigator/menu.hpp` — `MenuIconId` / icon alanı, `checked` / `toggle` desteği, genişletilmiş alt menüler (`submenu.new`, `submenu.view`, `submenu.sort`, `submenu.group`, `submenu.tags`, `submenu.compress`), `QuickAction` meta verisi ve yeni `MenuKind` gerekirse eklemeleri.
   - `include/navigator/archive.hpp` — `ArchiveFormat` (`Zip`, `TarZst`, `TarGz`, `SevenZ`), `create_archive(..., std::stop_token)`, `extract_smart(..., std::stop_token)`.
   - `include/navigator/appearance.hpp` — `BackdropStyle` (`Solid`, `SoftTint`, `GlassWash`), `kBuiltinBlackId` (`"oled_black"`), `kBuiltinNordId` (`"nord"`), `kBuiltinCatppuccinId` (`"catppuccin_mocha"`), `kBuiltinSlateId` (`"warm_slate"`), `accent_override`, `follow_system_accent`, `icon_pack`, `show_command_bar`, `address_bar_commands` alanları.
3. **UI İskelet Ön Tanımları (Sıfır Çakışma İçin):**
   - `src/ui/widgets/ui_context.hpp` — Wave 1 & Wave 2 için tüm yeni `Intent::Kind` ve `WidgetId` değerleri ön-tanımlanır.
   - `src/ui/widgets/icons.hpp` + `src/ui/widgets/icons.cpp` — Yeni `LineIcon` enum değerleri ve `icons.cpp` içinde minimalist fallback çizim case'leri eklenir (böylece `NAVIGATOR_WERROR=ON` altında derleme kırılmaz).
   - `src/ui/theme/theme.hpp` + `src/ui/theme/theme.cpp` — Yeni `Palette` token'ları (ör. `backdrop_wash`, `card_bg`, `divider`, `toolbar_bg`, `tag_dot_border`, `glass_highlight`) varsayılan değerleriyle eklenir.
4. **Modüler CMake ve i18n Uzantı Yuvaları (Extension Slots):**
   - `src/ui/CMakeLists.txt` dosyası içine şu 3 alt dosya `include(...)` edilir (Wave 0'da boş/geçerli CMake dosyaları olarak oluşturulur):
     - `src/ui/cmake/sources_menu.cmake` (Gemini Wave 1 & 2 kullanır)
     - `src/ui/cmake/sources_theme.cmake` (Cursor Wave 1 kullanır)
     - `src/ui/cmake/sources_views.cmake` (Cursor Wave 2 kullanır)
   - `tests/ui/CMakeLists.txt` dosyası içine şu 3 alt dosya `include(...)` edilir:
     - `tests/ui/cmake/tests_menu.cmake`
     - `tests/ui/cmake/tests_theme.cmake`
     - `tests/ui/cmake/tests_views.cmake`
   - `src/ui/i18n/i18n.cpp` içinde `kStrings[]` tablosuna şu 3 `.inc` dosyası `#include` edilir (Wave 0'da boş veya yorum satırlı oluşturulur):
     - `src/ui/i18n/strings_menu.inc` (Gemini kullanır)
     - `src/ui/i18n/strings_theme.inc` (Cursor Wave 1 kullanır)
     - `src/ui/i18n/strings_views.inc` (Cursor Wave 2 kullanır)
5. **Komut Kaydı ve Keymap Senkronu:**
   - Yeni komutlar `src/commands/builtin_commands.cpp` içine kaydedilir.
   - Yeni varsayılan kısayollar (örn. `Ctrl+Alt+D` Duplicate, `Alt+Enter` Properties) ekleniyorsa **aynı PR içinde** `src/commands/default_keymap.cpp`, `docs/keymap.md` (`## Phase 12 defaults`) ve `tests/integration/keymap_e2e_test.cpp` birlikte güncellenir — böylece CI kesintisiz yeşil kalır.
   - `docs/architecture.md` içine `v0.2.0` sözleşme notları eklenir.

---

### Wave 1 — 3 Ajan Tam Paralel Çalışma (Wave 0 merge edildikten sonraki güncel `main`'den dallanır)

- **Ajan 1 — Gemini Modelleri | Dal: `feat/gemini-context-menu`**
  - **Görev:** Sağ tık menüsü sorununu kalıcı olarak çözer ve RustyFiles tarzı Fluent + Aranabilir birleşik menüyü tüm görünümlere bağlar.
  - **Kapsam:**
    - `src/ui/menu/`: Quick Action ikon şeridi (Kes, Kopyala, Yapıştır, Yeniden Adlandır, Çoğalt, Çöp, Özellikler), satır ikonları (`LineIcon`), işaretli/toggle satırları, kademeli alt menüler (`Birlikte Aç`, `Yeni`, `Görünüm`, `Sırala`, `Gruplandır`, `Etiketler`, `Sıkıştır`), arama (type-ahead), pin (`★`) ve `M1`–`M7` kuralları korunur.
    - `src/ui/browser/browser_view.cpp`, `src/ui/browser/browser_modes_view.cpp`, `src/ui/browser/browser_chrome.cpp`, `src/ui/trash/trash_view.cpp`: `ptr.right_pressed` yakalanır (satırda değilse seçimi akıllı yönet, boş alanda `ListBackground` / `TrashBackground`, breadcrumb'da `Breadcrumb`).
    - `src/ui/workspace/workspace_view.cpp` ve `src/ui/sidebar/sidebar_view.cpp`: Eski `open_tab_menu` ve `sidebar_menu` yerine birleşik `ContextMenuOverlay` intent/tetikleme akışı kurulur.
    - `src/ui/shell/app.cpp` (Wave 1'de **YALNIZCA** Gemini bu dosyadaki menü yönlendirmelerine dokunabilir): Sağ tık menüsü intent'lerini `open_context_menu_at` ile bağlar; yeni alt menü aksiyonlarını komut kuyruğuna yönlendirir.
    - `src/ui/cmake/sources_menu.cmake`, `src/ui/i18n/strings_menu.inc`, `tests/ui/menu_model_test.cpp` + `tests/ui/cmake/tests_menu.cmake`.
  - **Entegrasyon Notu:** `docs/integration/gemini-wave1.md`

- **Ajan 2 — Claude Code | Dal: `feat/claude-core-features`**
  - **Görev:** `src/core/` altında platformdan ve SDL'den bağımsız saf C++20/23 çekirdek motorlarını yazar ve birim testlerini ekler.
  - **Kapsam:**
    - `src/core/tags.cpp` (`navigator/tags.hpp`): TagStore, 7 varsayılan renk, ekle/yeniden adlandır/renklendir/sil/etiketle, atomik `tags.json` I/O.
    - `src/core/shelf.cpp` (`navigator/shelf.hpp`): Sıralı benzersiz Shelf listesi, ekle/kaldır/taşıma sonrası güncelle (`relocate`)/eksik öğe temizliği.
    - `src/core/treemap.cpp` (`navigator/disk_usage.hpp`): Saf `squarify()` düzen algoritması ve ağaç sıralama yardımcıları.
    - `src/core/organizer.cpp` (`navigator/organizer.hpp`): Kural değerlendirme (ad/joker/uzantı/tür/boyut/yaş), şablon çözümü (`{name}`, `{ext}`, `{kind}`, `{year}`, `{month}`, `{day}`), yol kaçışı (path traversal) engelli `dry_run_plan()` ve JSON kalıcılığı.
    - `src/core/aliases.cpp` & `src/core/path_input.cpp` (`navigator/aliases.hpp`): `@alias` çözümleme, önek tamamlama ve adres çubuğu yer/komut ayrımı (URL dışlama dahil).
    - `src/core/appearance.cpp` (`navigator/appearance.hpp`): Yeni tema ID'leri, `BackdropStyle`, `accent_override`, `icon_pack`, `show_command_bar`, `address_bar_commands` JSON serileştirme/normalizasyon.
    - `src/core/CMakeLists.txt` ve `tests/core/` (`tags_test.cpp`, `shelf_test.cpp`, `treemap_test.cpp`, `organizer_test.cpp`, `aliases_test.cpp`, `appearance_test.cpp`, `tests/core/CMakeLists.txt`).
  - **Entegrasyon Notu:** `docs/integration/claude-wave1.md`

- **Ajan 3 — Cursor | Dal: `feat/cursor-visual-theme`**
  - **Görev:** RustyFiles'ın modern Fluent + Soft-Glass estetiğini Navigator'ın custom SDL3 renderer katmanına uygular.
  - **Kapsam:**
    - `src/ui/theme/theme.hpp` & `src/ui/theme/theme.cpp`: Rafine edilmiş Dark & Light paletler + yeni yerleşik **OLED Black**, **Nord**, **Catppuccin Mocha**, **Warm Slate** paletleri; özel accent rengi çözümü ve sistem masaüstü accent okuma desteği (GTK/GNOME/Cinnamon config/portal okuma gerekirse salt-okunur yardımcı); tüm paletler ve pasif panel dim varyantları için WCAG AA (>= 4.5:1) kontrast garantisi.
    - `src/ui/widgets/icons.hpp` & `src/ui/widgets/icons.cpp`: Lucide esinli net vektör ikon seti, geliştirilmiş çift tonlu klasör/dosya glifleri ve `LineIcon` kapsamının tamamlanması; tema klasöründen özel SVG/PNG ikon paketi yükleme desteği (`~/.config/navigator/themes/<name>/icons/`).
    - `src/ui/shell/background.hpp`, `src/ui/shell/background.cpp`, `src/ui/shell/painter.hpp`, `src/ui/shell/painter.cpp`: `Solid` / `SoftTint` / `GlassWash` arka plan katmanları, ince cam vurgusu ve yumuşak kart gölgeleri.
    - `src/ui/toolbar/command_bar_view.hpp` & `src/ui/toolbar/command_bar_view.cpp`: Üstte açılıp kapanabilir modern Komut Çubuğu (Yeni, Kes, Kopyala, Yapıştır, Yeniden Adlandır, Sil, Sırala, Görünüm, Raf, Düzenleyici hızlı butonları — saf `CommandQueue` + `Intent` üretir).
    - `src/ui/settings/appearance_page.hpp` & `src/ui/settings/appearance_page.cpp`: Görsel tema kartları, accent seçici, backdrop stili ve ikon paketi seçici; ayrıca yerleşik **Hız Testi (Speed Test)** sekmesi (`src/ui/settings/speed_test_view.hpp` / `.cpp`: klasör listeleme / küçük dosya kopyalama ölçümü).
    - `src/ui/cmake/sources_theme.cmake`, `src/ui/i18n/strings_theme.inc`, `tests/ui/theme_test.cpp` + `tests/ui/cmake/tests_theme.cmake`.
  - **Entegrasyon Notu:** `docs/integration/cursor-wave1.md` (özellikle `app.cpp`'nin `CommandBarView`, yeni temalar ve `SpeedTestView`'i nasıl çizeceğini yazar; `app.cpp`'ye doğrudan dokunmaz).

> **Checkpoint Merge #1 (Antigravity / Gemini):** Wave 1'deki 3 PR incelenir, tüm CI kapılarından geçirilir ve `main` dalına birleştirilir. Bu aşamada Navigator tam sağ tık menülü ve yeni modern tasarımlı hale gelir.

---

### Wave 2 — 3 Ajan Tam Paralel Çalışma (Checkpoint #1 sonrası güncel `main`'den dallanır)

- **Ajan 2 — Claude Code | Dal: `feat/claude-ops-platform`**
  - **Görev:** Tüm arka plan operasyonlarını, dosya özelliklerini, özet (hash) hesaplamalarını, disk kullanım taramasını, arşiv oluşturmayı ve Linux masaüstü eylemlerini `src/ops/` ve `src/platform/` içinde uygular.
  - **Kapsam:**
    - `src/ops/hash.cpp` (`navigator/properties.hpp`): Sıfır harici bağımlılıkla saf C++20 CRC32, MD5, SHA-1, SHA-256, SHA-512 motoru; `std::stop_token` iptali ve ilerleme callback'i.
    - `src/ops/disk_scanner.cpp` (`navigator/disk_usage.hpp`): Çok iş parçacıklı, `st_dev`/`st_ino` hardlink tekilleştirmeli, iptal edilebilir disk kullanım tarayıcısı (ağaç + en büyükten küçüğe düz liste).
    - `src/ops/archive.cpp` (`navigator/archive.hpp`): `libarchive` üzerinden `.zip`, `.tar.zst`, `.tar.gz`, `.7z` arşiv oluşturma (`create_archive`) ve akıllı çıkarma (`extract_smart`: tek kök klasör varsa doğrudan çıkar, birden fazla kök öğe varsa arşiv adında alt klasör aç).
    - `src/ops/simple_ops.cpp` & `src/ops/engine.cpp`: `Duplicate` (çakışmasız benzersiz kopya), `NewFile` (Boş / `.txt` / `.md` / `.sh` şablonları), `FolderWithSelection` (seçili öğeleri yeni klasöre taşıma, tek adımda Undo destekli), `CreateSymlink`, `PasteClipboardAsFile` (metin/PNG verisini dosya olarak kaydetme), `RotateImage` (JPEG/PNG kayıpsız/kaliteli 90° CW/CCW döndürme, mevcut libjpeg/libpng ile), `ApplyOrganizerPlan` (`IOperationQueue` üzerinden tamamen Undo destekli toplu düzenleme).
    - `src/platform/file_props.cpp` (`navigator/properties.hpp`): POSIX `stat`/`chmod` (`rwx` matrisi, sekizlik mod, sahip/grup okuma) ve `/proc/*/fd` taraması ile dosyayı açık tutan süreçleri (`find_locking_processes`) bulma.
    - `src/platform/desktop_actions.cpp`: Linux masaüstü duvar kağıdı ayarlama (GNOME `gsettings`, Cinnamon `gsettings`, KDE `plasma-apply-wallpaperimage` / dbus, XFCE `xfconf-query` — ortam algılamalı güvenli `ProcessRunner`), güvenli adres çubuğu komut çalıştırıcısı (`fork/execvp`, asla `sh -c` yok).
    - `src/ops/CMakeLists.txt`, `src/platform/CMakeLists.txt`, `tests/ops/` (`hash_test.cpp`, `disk_scanner_test.cpp`, `archive_create_test.cpp`, `simple_ops_extra_test.cpp`), `tests/platform/` (`file_props_test.cpp`, `desktop_actions_test.cpp`).
  - **Entegrasyon Notu:** `docs/integration/claude-wave2.md`

- **Ajan 3 — Cursor | Dal: `feat/cursor-feature-views`**
  - **Görev:** Yeni UI alt klasörlerinde (sıfır çakışma!) tüm RustyFiles özellik görünümlerini yazar.
  - **Mimari Kural (ÖNEMLİ):** Claude Code ile aynı dalgada paralel çalışıldığı için UI görünümleri **saf veri/frame & callback deseni** (`struct ...Frame`) veya Wave 0 headerlarındaki veri yapılarıyla çalışır; `src/ops/` veya `src/platform/` implementasyonlarına doğrudan link bağımlılığı kurmaz!
  - **Kapsam:**
    - `src/ui/shelf/` (`shelf_view.hpp`, `shelf_view.cpp`): Açılır/kapanır Raf (Shelf) şeridi/paneli; öğe listesi, sürükle-bırak/ekle, "Buraya Kopyala / Taşı / Sıkıştır / Kaldır / Temizle" butonları.
    - `src/ui/diskusage/` (`disk_usage_view.hpp`, `disk_usage_view.cpp`): Etkileşimli Squarified Treemap tuvali (hover tooltip, tıklayarak klasör içine inme, breadcrumb ile yukarı çıkma) + yan/alt en büyükten küçüğe boyut listesi.
    - `src/ui/properties/` (`properties_view.hpp`, `properties_view.cpp`, `hash_panel.hpp`, `hash_panel.cpp`): Sekmeli Özellikler penceresi/paneli — **Genel** (boyut, tip, sembolik bağ, etiketler), **İzinler** (`rwx` onay kutuları, sekizlik değer, sahip, dosyayı kilitleyen uygulamalar listesi), **Özetler / Hashes** (CRC32/MD5/SHA-1/SHA-256/SHA-512 satırları, ilerleme çubuğu, Kopyala butonu, Karşılaştır giriş alanı + yeşil tik / kırmızı çarpı).
    - `src/ui/organizer/` (`organizer_view.hpp`, `organizer_view.cpp`): Klasör Düzenleyici kural oluşturucu + zorunlu Dry-Run önizleme tablosu + Uygula / Geri Al aksiyonları.
    - `src/ui/tags/` (`tags_popup.hpp`, `tags_popup.cpp`): Etiket oluşturma, adlandırma, renk seçme ve yönetme açılır penceresi.
    - `src/ui/cmake/sources_views.cmake`, `src/ui/i18n/strings_views.inc`, `tests/ui/` (headless view/geometri/hit-test testleri + `tests/ui/cmake/tests_views.cmake`).
  - **Entegrasyon Notu:** `docs/integration/cursor-wave2.md`

- **Ajan 1 — Gemini Modelleri | Dal: `feat/gemini-browser-enhancements`**
  - **Görev:** Wave 1 ile `main`'e giren `tags` ve `aliases` çekirdeklerini mevcut dosya tarayıcısı, kenar çubuğu ve adres çubuğu bileşenlerine bağlar; isteğe bağlı Klasör Boyutu gösterimini ekler.
  - **Kapsam:**
    - `src/ui/browser/browser_model.hpp`, `browser_model.cpp`, `browser_view.cpp`, `browser_modes_view.cpp`: Öğelere atanmış renkli etiket noktalarının satır/kartlarda çizimi, isteğe bağlı klasör boyutu önbellek/sütun gösterimi.
    - `src/ui/sidebar/sidebar_model.hpp`, `sidebar_model.cpp`, `sidebar_view.cpp`: Kenar çubuğunda **Etiketler (Tags)** bölümü ve tıklayarak etikete göre filtreleme.
    - `src/ui/path/path_entry.hpp`, `path_entry.cpp`, `src/ui/workspace/goto_popup.cpp`: GoTo / Adres çubuğunda `@alias` tamamlama önerileri ve çözümü.
    - `src/ui/i18n/strings_menu.inc` (gerekirse yeni tarayıcı etiket/boyut anahtarları), `tests/ui/` ilgili model testleri.
  - **Entegrasyon Notu:** `docs/integration/gemini-wave2.md`

---

### Wave 3 — Final Entegrasyon, Doğrulama & `v0.2.0` Release (`Antigravity / Gemini` | Dal: `integrate/v0.2-release`)

1. Wave 2 PR'larını (`feat/claude-ops-platform`, `feat/cursor-feature-views`, `feat/gemini-browser-enhancements`) inceler, tüm test ve tidy kontrollerini doğrular ve `main` dalına sırayla merge eder.
2. `docs/integration/*.md` yönergelerini izleyerek `src/ui/shell/app.cpp` ve `src/app/main.cpp` içinde tüm parçaları uçtan uca bağlar:
   - Command Bar, Shelf paneli, Disk Usage sekmesi, Properties/Hashes paneli (`Alt+Enter`), Folder Organizer, Archive Compress/Smart Extract, Wallpaper/Rotate/Duplicate/NewFile/Symlink/Lockers, Address-Bar komutları, Speed Test, yeni tema kartları.
3. Yeni varsayılan kısayollar veya dokümantasyon güncellemeleri varsa `docs/keymap.md`, `tests/integration/keymap_e2e_test.cpp`, `docs/features.md`, `docs/architecture.md` dosyalarını senkronlar.
4. Tüm CI kapılarını yerel ve GitHub Actions üzerinde çalıştırır (`check-format.sh`, `dev` build + `ctest`, `clang-18` + `run-tidy.sh`, X11 `xvfb-run` smoke).
5. `CMakeLists.txt` sürümünü `0.2.0` yapar, yeni tema ekran görüntülerini (`docs/images/`) alır, `CHANGELOG.md` ve `README.md` günceller, `.deb` paketi üretir ve `v0.2.0` GitHub release yayınlar.

---

## 5. Katı Dosya Sahipliği Matrisi ve Çakışma Önleme Kuralları

| Dalga | Ajan | Dal Adı (Branch) | Yetkili Dizin / Dosyalar (Owns) | Kesinlikle Yasak Dosyalar (Forbidden) |
|---|---|---|---|---|
| **Wave 0** | **Gemini (Antigravity)** | `feat/v0.2-contracts` | `include/navigator/*`, `src/ui/widgets/ui_context.hpp`, `src/ui/widgets/icons.hpp`, `src/ui/widgets/icons.cpp`, `src/ui/theme/theme.hpp`, `src/ui/theme/theme.cpp`, `src/ui/cmake/*.cmake`, `tests/ui/cmake/*.cmake`, `src/ui/i18n/strings_*.inc`, `src/ui/i18n/i18n.cpp`, `src/ui/CMakeLists.txt`, `tests/ui/CMakeLists.txt`, `src/commands/builtin_commands.cpp`, `src/commands/default_keymap.cpp`, `docs/keymap.md`, `docs/architecture.md`, `tests/integration/keymap_e2e_test.cpp` | `src/core/`, `src/ops/`, `src/platform/` implementasyonları |
| **Wave 1** | **Gemini Modelleri** | `feat/gemini-context-menu` | `src/ui/menu/*`, `src/ui/browser/browser_view.cpp`, `src/ui/browser/browser_modes_view.cpp`, `src/ui/browser/browser_chrome.cpp`, `src/ui/trash/trash_view.cpp`, `src/ui/workspace/workspace_view.cpp`, `src/ui/sidebar/sidebar_view.cpp`, `src/ui/shell/app.cpp` (yalnızca menü yönlendirmesi), `src/ui/cmake/sources_menu.cmake`, `src/ui/i18n/strings_menu.inc`, `tests/ui/menu_model_test.cpp`, `tests/ui/cmake/tests_menu.cmake`, `docs/integration/gemini-wave1.md` | `include/navigator/*`, `src/core/*`, `src/ops/*`, `src/platform/*`, `src/ui/theme/*`, `src/ui/toolbar/*`, `src/ui/settings/*`, `src/ui/i18n/i18n.cpp`, `src/ui/CMakeLists.txt`, `src/commands/default_keymap.cpp` |
| **Wave 1** | **Claude Code** | `feat/claude-core-features` | `src/core/*` (`tags.cpp`, `shelf.cpp`, `treemap.cpp`, `organizer.cpp`, `aliases.cpp`, `path_input.cpp`, `appearance.cpp`, `CMakeLists.txt`), `tests/core/*`, `docs/integration/claude-wave1.md` | `include/navigator/*`, `src/ui/*`, `src/app/*`, `src/ops/*`, `src/platform/*`, `src/commands/*`, kök `CMakeLists.txt` |
| **Wave 1** | **Cursor** | `feat/cursor-visual-theme` | `src/ui/theme/*`, `src/ui/widgets/icons.*`, `src/ui/shell/background.*`, `src/ui/shell/painter.*`, `src/ui/toolbar/*`, `src/ui/settings/*`, `src/ui/cmake/sources_theme.cmake`, `src/ui/i18n/strings_theme.inc`, `tests/ui/theme_test.cpp`, `tests/ui/cmake/tests_theme.cmake`, `docs/integration/cursor-wave1.md` | `include/navigator/*`, `src/ui/shell/app.cpp`, `src/app/*`, `src/ui/menu/*`, `src/ui/browser/*`, `src/ui/i18n/i18n.cpp`, `src/ui/CMakeLists.txt`, `src/core/*`, `src/commands/default_keymap.cpp` |
| **Wave 2** | **Claude Code** | `feat/claude-ops-platform` | `src/ops/*`, `src/platform/*`, `tests/ops/*`, `tests/platform/*`, `docs/integration/claude-wave2.md` | `include/navigator/*`, `src/ui/*`, `src/app/*`, `src/core/*`, `src/commands/*`, kök `CMakeLists.txt` |
| **Wave 2** | **Cursor** | `feat/cursor-feature-views` | `src/ui/shelf/*`, `src/ui/diskusage/*`, `src/ui/properties/*`, `src/ui/organizer/*`, `src/ui/tags/*`, `src/ui/cmake/sources_views.cmake`, `src/ui/i18n/strings_views.inc`, `tests/ui/cmake/tests_views.cmake` + yeni view testleri, `docs/integration/cursor-wave2.md` | `include/navigator/*`, `src/ui/shell/app.cpp`, `src/app/*`, `src/ui/browser/*`, `src/ui/sidebar/*`, `src/ui/menu/*`, `src/ui/i18n/i18n.cpp`, `src/ui/CMakeLists.txt`, `src/ops/*`, `src/platform/*`, `src/commands/default_keymap.cpp` |
| **Wave 2** | **Gemini Modelleri** | `feat/gemini-browser-enhancements` | `src/ui/browser/browser_model.*`, `src/ui/browser/browser_view.cpp`, `src/ui/browser/browser_modes_view.cpp`, `src/ui/sidebar/sidebar_model.*`, `src/ui/sidebar/sidebar_view.cpp`, `src/ui/path/path_entry.*`, `src/ui/workspace/goto_popup.cpp`, `src/ui/i18n/strings_menu.inc`, `tests/ui/` (tarayıcı/sidebar testleri), `docs/integration/gemini-wave2.md` | `include/navigator/*`, `src/ui/shell/app.cpp`, `src/ui/shelf/*`, `src/ui/diskusage/*`, `src/ui/properties/*`, `src/ui/organizer/*`, `src/ui/tags/*`, `src/ops/*`, `src/platform/*`, `src/commands/default_keymap.cpp` |
| **Wave 3** | **Antigravity (Gemini)** | `integrate/v0.2-release` | Tüm repo (yalnızca final entegrasyon, PR merge, `app.cpp` bağlama, sürümleme, `.deb` ve release) | — |

### Çakışma Önleme Altın Kuralları

1. **Public Header Dondurma Kuralı:** `include/navigator/*.hpp` dosyaları Wave 0 sonunda dondurulur. Wave 1 veya Wave 2 sırasında bir ajan sözleşmede eksik alan/fonksiyon fark ederse **headerı kendi başına değiştirmez**; `docs/integration/<ajan>-<dalga>.md` dosyasına yazar ve durumu kullanıcıya/koordinatöre raporlar.
2. **Merkezi Dosyalara Dokunma Yasağı:** Claude Code ve Cursor **ASLA** `src/ui/shell/app.cpp`, `src/app/main.cpp`, kök `CMakeLists.txt`, `src/ui/CMakeLists.txt`, `tests/ui/CMakeLists.txt` veya `src/ui/i18n/i18n.cpp` dosyalarını düzenlemez. Yeni kaynak dosyalarını kendi `.cmake` yuvasına, yeni çeviri satırlarını kendi `.inc` yuvasına, `app.cpp` bağlama adımlarını ise `docs/integration/<ajan>-<dalga>.md` notuna ekler.
3. **Eklenti / Modül İzolasyonu:** Cursor Wave 2 (`src/ui/shelf`, `diskusage`, `properties`, `organizer`, `tags`) dosyaları Claude Code Wave 2'ye (`src/ops`, `src/platform`) link bağımlılığı kurmamalıdır; yalnızca Wave 0 headerlarındaki veri yapılarını ve `...Frame` callback/intent arayüzlerini kullanır.

---

## 6. GitHub İş Akışı, PR Kuralları ve Zorunlu Kalite Kapıları (CI Gates)

### Git & GitHub Kuralları
- `main` dalına doğrudan commit veya push yapılmaz.
- Paylaşılan dallara asla `git push --force` atılmaz.
- Her ajan işine güncel `main`'den yeni dal açarak başlar:
  ```bash
  git checkout main && git pull origin main
  git checkout -b <dal-adi>
  ```
- Commit biçimi (Conventional Commits): `feat(menu): ...`, `feat(core): ...`, `feat(ui): ...`, `feat(ops): ...`, `test(...): ...`, `docs(...): ...`.
- İş bitiminde dal GitHub'a push edilir ve `main` tabanlı PR açılır:
  ```bash
  git push -u origin <dal-adi>
  gh pr create --base main --head <dal-adi> --title "<başlık>" --body "<kontrol listesi>"
  ```
- PR açıklamasında şu kontrol listesi yer almalıdır:
  - [ ] `bash scripts/check-format.sh` geçti
  - [ ] `cmake --preset dev && cmake --build --preset dev && ctest --preset dev` geçti
  - [ ] `clang-18` + `bash scripts/run-tidy.sh build/clang` geçti
  - [ ] (UI/App PR'ları) `SDL_VIDEODRIVER=x11 xvfb-run -a ./build/dev/src/app/navigator --frames 120` geçti
  - [ ] Yalnızca yetkili dosyalara dokunuldu
  - [ ] `docs/integration/<ajan>-<dalga>.md` güncellendi

### Yerel Doğrulama Komutları (`.github/workflows/ci.yml` ile Birebir)

```bash
# 1. Biçim kontrolü (gerekirse --fix ile düzelt)
bash scripts/check-format.sh

# 2. GCC-13 / Dev (-Werror) derleme ve Catch2 testleri
cmake --preset dev
cmake --build --preset dev
ctest --preset dev

# 3. Clang-18 + clang-tidy-18 statik analizi (WarningsAsErrors: '*')
cmake --preset dev -B build/clang -DCMAKE_C_COMPILER=clang-18 -DCMAKE_CXX_COMPILER=clang++-18
cmake --build build/clang
bash scripts/run-tidy.sh build/clang

# 4. X11 Headless Smoke Test (UI veya App değişikliklerinde)
SDL_VIDEODRIVER=x11 xvfb-run -a ./build/dev/src/app/navigator --frames 120
```

### Kritik Depo Tuzakları (Her Ajan Bilmeli!)

1. **`tests/integration/keymap_e2e_test.cpp` Doc-Sync Kuralı:** Bu test `docs/keymap.md` dosyasını çalışma zamanında okur ve `default_keymap.cpp` ile satır satır kıyaslar. Yeni kısayol ekleyen herkes aynı anda hem `docs/keymap.md` hem `keymap_e2e_test.cpp` efekt testini güncellemek zorunda olduğu için **Wave 1 ve Wave 2 ajanları `src/commands/default_keymap.cpp` dosyasına DOKUNMAMALIDIR** (yalnızca Wave 0 ve Wave 3 günceller).
2. **`tests/ui/i18n_test.cpp` Çeviri Kapısı:** Eklenen her UI anahtarının hem **İngilizce** hem **Türkçe** karşılığı dolu olmalıdır; `tr_count()` kullanan çoğul anahtarların `.other` biçimi her iki dilde tanımlanmalıdır. Boş string veya eksik `.other` testi kırar.
3. **`tests/ui/theme_test.cpp` WCAG AA Kontrast Kapısı:** Tüm temalarda (yeni eklenen **OLED Black**, **Nord**, **Catppuccin Mocha**, **Warm Slate** ve pasif panel `dimmed()` varyantları dahil) metin kontrast oranı **>= 4.5:1** olmak zorundadır.
4. **`-Werror` ve `clang-tidy-18` Sıfır Uyarı Politikası:** `dev` preset'inde `NAVIGATOR_WERROR=ON`, `.clang-tidy` içinde `WarningsAsErrors: '*'` aktiftir. Kullanılmayan parametre, eksik `const`, `std::optional` korumasız erişim veya `modernize-*` uyarıları derlemeyi/CI'ı başarısız kılar.
5. **Yeni Apt Bağımlılığı Yok:** `.github/workflows/ci.yml` (`APT_BUILD_DEPS`) dışına kütüphane eklenmez. Örneğin hash algoritmaları (CRC32, MD5, SHA-1, SHA-256, SHA-512) `src/ops/hash.cpp` içinde saf C++20 ile yazılır.
6. **UI Thread Bloklanamaz:** Disk tarama, hash hesaplama, arşiv sıkıştırma/çıkarma ve `/proc` taraması gibi bloklayıcı işler asla UI thread'de çalışmaz ve `std::stop_token` iptaline uyar.
7. **Public Header Hijyeni:** `include/navigator/*.hpp` dosyalarında kesinlikle SDL3, GIO, ImGui veya `nlohmann/json.hpp` tipleri bulunamaz.
8. **Test Güvenliği:** Dosya oluşturan, taşıyan veya silen her test yalnızca geçici izole fixture dizinleri (`TempDir`) kullanır.

---

## 7. Ajanlara Özel Kopyala-Yapıştır Başlatma Promptları

### Wave 0 — Gemini (Antigravity)
> `AGENTS.md` dosyasını oku ve **Wave 0 (`feat/v0.2-contracts`)** görev paketini eksiksiz uygula. Tüm yeni public header sözleşmelerini (`tags.hpp`, `shelf.hpp`, `disk_usage.hpp`, `properties.hpp`, `organizer.hpp`, `aliases.hpp`), mevcut header genişletmelerini, `Intent::Kind`/`LineIcon`/`Palette` ön tanımlarını, modüler `.cmake`/`.inc` uzantı yuvalarını, `builtin_commands.cpp` / `default_keymap.cpp` / `docs/keymap.md` / `keymap_e2e_test.cpp` senkronunu ve `docs/architecture.md` güncellemesini yap. `check-format.sh`, `dev` build+ctest, `clang-tidy-18` ve `xvfb-run` testlerini geçirip `feat/v0.2-contracts` dalında GitHub PR aç ve `main`'e birleştir.

### Wave 1 — Gemini Modelleri
> `AGENTS.md` dosyasını oku. Wave 0 `main`'e birleştirildikten sonra güncel `main`'den `feat/gemini-context-menu` dalını aç ve **Wave 1 — Ajan 1 (Gemini)** görev paketini uygula: sağ tık menüsü eksikliğini tüm 5 görünüm, arka plan, breadcrumb, Çöp Kutusu, sekme ve kenar çubuğunda çöz; `ContextMenuOverlay` içine Quick Action bar, satır ikonları, toggle/checkmark ve kademeli alt menüler ekle (`M1`–`M7` ve arama/pin özelliklerini koruyarak). Yetki sınırları dışına çıkma, `docs/integration/gemini-wave1.md` notunu yaz, tüm CI kapılarını doğrula ve GitHub'da `main` için PR aç.

### Wave 1 — Claude Code
> `CLAUDE.md` ve `AGENTS.md` dosyalarını oku. Güncel `main` dalından `feat/claude-core-features` dalını aç ve **Wave 1 — Ajan 2 (Claude Code)** görev paketini uygula (`src/core/` altında `tags.cpp`, `shelf.cpp`, `treemap.cpp`, `organizer.cpp`, `aliases.cpp`, `path_input.cpp` genişletmesi, `appearance.cpp` genişletmesi ve `tests/core/` Catch2 testleri). Public headerlara, `src/ui/` veya `src/app/` dizinlerine dokunma; `docs/integration/claude-wave1.md` dosyasını yaz, tüm format/build/ctest/clang-tidy-18 kapılarını geçir ve GitHub'da `main` için PR aç.

### Wave 1 — Cursor
> `AGENTS.md` dosyasını oku. Güncel `main` dalından `feat/cursor-visual-theme` dalını aç ve **Wave 1 — Ajan 3 (Cursor)** görev paketini uygula: RustyFiles estetiğine göre `src/ui/theme/`, `src/ui/widgets/icons.*`, `src/ui/shell/background.*`, `src/ui/shell/painter.*`, `src/ui/toolbar/command_bar_view.*`, `src/ui/settings/appearance_page.*` ve `src/ui/settings/speed_test_view.*` modüllerini geliştir; OLED Black, Nord, Catppuccin Mocha, Warm Slate temalarını ve ikon paketi desteğini ekle. `src/ui/shell/app.cpp`, `src/ui/CMakeLists.txt` ve `src/ui/i18n/i18n.cpp` dosyalarına dokunmadan `sources_theme.cmake`, `tests_theme.cmake`, `strings_theme.inc` yuvalarını kullan, `docs/integration/cursor-wave1.md` yaz, WCAG AA + CI kapılarını geçir ve GitHub'da `main` için PR aç.

### Wave 2 — Claude Code
> `CLAUDE.md` ve `AGENTS.md` dosyalarını oku. Checkpoint #1 sonrası güncel `main` dalından `feat/claude-ops-platform` dalını aç ve **Wave 2 — Ajan 2 (Claude Code)** görev paketini uygula (`src/ops/` ve `src/platform/` altında saf C++20 `hash.cpp`, `disk_scanner.cpp`, `archive.cpp` create+smart extract, Duplicate/NewFile/FolderWithSelection/Symlink/ClipboardPaste/Rotate, `file_props.cpp` POSIX chmod+`/proc/*/fd` lockers, `desktop_actions.cpp` wallpaper+safe address cmd ve `tests/ops/` + `tests/platform/` testleri). UI dosyalarına dokunma, `docs/integration/claude-wave2.md` yaz, tüm CI kapılarını geçir ve GitHub'da `main` için PR aç.

### Wave 2 — Cursor
> `AGENTS.md` dosyasını oku. Checkpoint #1 sonrası güncel `main` dalından `feat/cursor-feature-views` dalını aç ve **Wave 2 — Ajan 3 (Cursor)** görev paketini uygula: `src/ui/shelf/`, `src/ui/diskusage/` (Squarified Treemap), `src/ui/properties/` (Genel + İzinler + Hashes), `src/ui/organizer/` (kural editörü + dry-run önizleme) ve `src/ui/tags/` UI görünümlerini saf veri/callback (`Frame`) deseniyle yaz. `app.cpp`, `src/ops/`, `src/platform/` dosyalarına dokunma; `sources_views.cmake`, `tests_views.cmake`, `strings_views.inc` yuvalarını kullan, `docs/integration/cursor-wave2.md` yaz, tüm CI kapılarını geçir ve GitHub'da `main` için PR aç.

### Wave 2 — Gemini Modelleri
> `AGENTS.md` dosyasını oku. Checkpoint #1 sonrası güncel `main` dalından `feat/gemini-browser-enhancements` dalını aç ve **Wave 2 — Ajan 1 (Gemini)** görev paketini uygula: Wave 1'de eklenen `tags` ve `aliases` çekirdeklerini mevcut tarayıcıya bağla (`browser_model.*`, `browser_view.cpp`, `browser_modes_view.cpp` renkli etiket noktaları + isteğe bağlı klasör boyutu sütunu; `sidebar_*` Etiketler bölümü ve filtreleme; `path_entry.*` + `goto_popup.cpp` `@alias` tamamlama). Yeni feature-view dizinlerine ve `app.cpp`'ye dokunma, `docs/integration/gemini-wave2.md` yaz, tüm CI kapılarını geçir ve GitHub'da `main` için PR aç.

### Wave 3 — Antigravity / Gemini (Final Entegrasyon & Release)
> `AGENTS.md` dosyasını oku ve **Wave 3 (`integrate/v0.2-release`)** görev paketini uygula. Wave 2'deki tüm açık PR'ları inceleyip `main` dalına birleştir, ardından `docs/integration/*.md` notlarına göre `src/ui/shell/app.cpp` içinde tüm `v0.2.0` özelliklerini uçtan uca bağla. Tüm format, GCC dev build+ctest, `clang-tidy-18` ve X11 `xvfb-run` kapılarını doğrula; yeni ekran görüntüleri, `CHANGELOG.md`, `README.md`, `0.2.0` sürüm numarası ve `.deb` paketiyle `v0.2.0` release'ini hazırla.
