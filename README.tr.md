```markdown
# CS2 Oto Müzik & Ses Kontrolcüsü

> **English:** For the English version of this documentation, see [README.md](README.md).

**Counter-Strike 2** için **Game State Integration (GSI)** altyapısını kullanan; VAC güvenli, hafif ve olay tabanlı (event-driven) çalışan otomatik müzik ve ses seviyesi kontrolcüsü.

## Özellikler
- **VAC Güvenli GSI Altyapısı:** Oyun belleğine müdahale etmez; CS2'nin yerel ağ üzerinden sunduğu resmi JSON verilerini (`127.0.0.1:3000`) okur ve açılışta `gamestate_integration_music.cfg` dosyasını otomatik oluşturur.
- **Akıllı Raund ve Maç Otomasyonu:** Aktif çatışma/raund anında müziği otomatik duraklatır veya sesini kısar; öldüğünde, ısınmada (warmup), satın alma süresinde (freezetime) veya raund sonunda tekrar açar.
- **Bomba Odak Modu:** Bomba kurulduğunda müziği kısarak oyun içi seslere odaklanmanı sağlar.
- **Yumuşak Ses Geçişi:** Windows WASAPI oturumları üzerinden ani ses patlamaları yerine pürüzsüz geçiş uygular.
- **Klavye ve Fare Kısayolu:** `F9` gibi klavye tuşlarının yanı sıra `Mouse 3`, `Mouse 4` ve `Mouse 5` tuşlarıyla otomasyonu tek tıkla duraklatıp açabilme.
- **Düşük Kaynak Tüketimi ve Otomatik Kapanma:** Olay tabanlı yapısı sayesinde boşta neredeyse `0%` CPU ve düşük RAM harcar; CS2 kapandığında uygulama kendiliğinden kapanır.
- **Steam Başlatma Entegrasyonu:** Uygulamayı açıp ardından CS2'yi başlatan hazır Steam başlatma komutunu tek tıkla panoya kopyalar.

## Kurulum ve Kullanım
1. Sağ taraftaki **Releases** bölümünden en güncel `CS2_OtoMuzik.exe` dosyasını indirip sabit bir klasöre koyun.
2. Programı bir kez çalıştırın; CS2 `cfg` klasörüne `gamestate_integration_music.cfg` dosyası otomatik oluşturulacaktır.
3. Uygulama penceresindeki **Steam Komutu** butonuna tıklayarak başlatma komutunu panoya kopyalayın.
4. Steam'de **Kütüphane -> Counter-Strike 2 (Sağ Tık) -> Özellikler -> Genel -> Başlatma Seçenekleri** alanına yapıştırın:
   ```text
   "C:\Yol\CS2_OtoMuzik.exe" %command%