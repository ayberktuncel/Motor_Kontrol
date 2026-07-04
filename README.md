# STM32 Blue Pill ile Çok Fonksiyonlu DC Motor Kontrol Sistemi

Bu proje, **STM32F103C8T6 (Blue Pill)** mikrodenetleyicisi kullanılarak donanım ve yazılım bileşenleriyle geliştirilmiş, gelişmiş bir DC motor sürücü ve kontrol sistemidir. Sistem; PWM ile hız kontrolü, akım koruması, yazılımsal ivmelenme rampası ve kullanıcı dostu bir OLED menü arayüzü içermektedir.

---

## 🛠️ Sistem Özellikleri ve Donanım Mimarisi

* **Mikrodenetleyici:** STM32F103C8T6 (Blue Pill)
* **Motor Sürücü Konfigürasyonu:** H-Köprüsü tabanlı yön ve hız kontrolü (`MOTOR_IN1` ve `MOTOR_IN2` pinleri üzerinden).
* **Geri Besleme ve Sensörler:** 
  * Hız kontrolü için analog potansiyometre (ADC Channel 1).
  * Gerçek zamanlı akım takibi ve aşırı akım koruması için akım sensörü (ADC Channel 2).
* **Kullanıcı Arayüzü:** I2C protokolü ile haberleşen **SSD1306 OLED Ekran** ve harici bir mod değiştirme butonu (`BUTTON_Pin`).

### 📌 Çevre Birimleri (Peripherals) Konfigürasyonu
* **TIM2 (PWM Mode Ch1):** Motor sürücüye uygulanacak kare dalga (PWM) sinyalini üretir (Period: 1000, Prescaler: 72).
* **TIM3 (Base Interrupt):** Motorun ani kalkış/duruş yapmasını engelleyen **yazılımsal ivmelenme rampasını** kontrol eder ve otonom mod zamanlamasını yönetir.
* **ADC1 (Regular Group):** Potansiyometre ve akım sensörü verilerini sırayla örneklemek için kanal değiştirme algoritmasıyla çalışır.
* **EXTI3 (External Interrupt):** Sinyal sıçramalarını (bouncing) önlemek amacıyla **300ms yazılımsal debounce korumalı** buton kesmesidir.

![STM32CubeMX Pin Konfigürasyonu](resimler/ioc_ekrani.png)

### 🔌 Devre Şeması
![Devre Şeması ve Kurulum](resimler/devre_semasi.jpg)

---

## 🕹️ Çalışma Modları ve Menü Yapısı

Sistem açılışta 3 saniye boyunca ekip üyelerinin isimlerini gösteren bir karşılama ekranıyla başlar. Ardından buton kesmesi ile tetiklenen 4 ana mod and 1 koruma modu arasında geçiş yapar:

| Mod Adı | Açıklama |
| :--- | :--- |
| **MOD_1_CW (İleri Yön Testi)** | Motor ileri yönde (`CW`) döner. Hızı potansiyometre üzerinden anlık ayarlanır. |
| **MOD_2_CCW (Geri Yön Testi)** | Motor ters yönde (`CCW`) döner. Hızı potansiyometre üzerinden anlık ayarlanır. |
| **MOD_3_STALL (Kilitlenme Testi)** | Motor ileri yönde çalışırken akım sürekli izlenir. Akım **1.0A** değerini aşarsa sistem motoru durdurur ve hata moduna geçer. |
| **MOD_4_AUTO (Otonom 4Q Modu)** | Motor harici müdahale olmaksızın otomatik çalışır. TIM3 kesmesiyle her 500 tick'te bir yön değiştirir ve yumuşak ivmelenmeyle `%80` güce ulaşır. |
| **MOD_HATA (Aşırı Akım Modu)** | Kilitlenme veya aşırı zorlanma durumunda devreye girer. Akım güvenli seviyeye (**< 0.2A**) düşene kadar motoru kilitli tutar. |

---

## 📸 Projeden Görseller

### 1. Donanım ve Devre Kurulumu
Sistemin genel donanım mimarisi, bağlantıları ve test ortamının kurulumu:
![Donanım Genel Bilgi](resimler/donanim_info.JPEG)

### 2. Menü Arayüzü ve OLED Ekranı
OLED ekran üzerinde aktif mod, hesaplanan RPM (Nominal hız kontrolü dahil), motor voltajı ve çekilen anlık akım dinamik olarak yazdırılır:
![OLED Menü Ekranı](resimler/menu_ekrani.JPEG)

### 3. Çalışma ve Güvenlik Testleri
Farklı çalışma modları ve akım koruma sınırlarının test anlarına ait görseller:
* **İleri Yön Hız Kontrolü:** ![İleri Yön Testi](resimler/ileri_yon.JPEG)
* **Akım Koruma (Stall) Testi:** ![Akım Koruma Testi](resimler/kilitlenme_testi.JPEG)
* **Otonom 4-Bölge (4Q) Çalışma Testi:** ![Otonom Mod Testi](resimler/4q_testi.JPEG)

---

## 🚀 Projeyi Derleme ve Çalıştırma

1. Bu depoyu (repository) bilgisayarınıza klonlayın veya `.zip` olarak indirin.
2. `Motor_Kontrol_V2_Encoder.ioc` dosyasını **STM32CubeIDE** üzerinde açarak projenin otomatik generate edilmesini sağlayın.
3. Projenizi derleyin (**Build Project**).
4. Bir ST-LINK vasıtasıyla kodları STM32 Blue Pill kartınıza yükleyin (**Flash**).