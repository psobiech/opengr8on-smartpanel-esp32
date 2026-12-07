# Funkcje panelu

Lista funkcji firmware `opengr8on-smartpanel-esp32` — emulatora modułu Grenton **SMART_PANEL_FM_4**
na płytce Waveshare ESP32-S3-Touch-LCD-4.3. Szczegóły konfiguracji, budowania i protokołu:
[README.md](README.md). Cel: te same funkcje i ten sam wygląd co
[opengr8on-smartpanel-rp2350](../opengr8on-smartpanel-rp2350) (jego `FEATURES.md`); różnice
wynikają ze sprzętu płytki i są opisane niżej. Plan i stan prac: [TODO.md](TODO.md).

## 1. Przyciski

- **16 przycisków** (`PANEL_BUTTON` 1–16): 3 strony × 4 pola dotykowe (ćwiartki głównego obszaru
  680×480 po lewej, łącznie z obszarem OLED-a) i 4 kwadratowe pola boczne 120×120 w kolumnie po prawej (`PANEL_BUTTON` 13–16,
  widoczne zawsze; zamiast czwartej strony prawdziwego panelu).
- **Tryby przycisku** (`Mode`): monostabilny, bistabilny (przełącza `Value` przy każdym
  naciśnięciu), zablokowany (nic nie zgłasza). Wyjście z trybu bistabilnego zeruje stan.
- **Zdarzenia w CLU**: `OnSwitchOn`, `OnSwitchOff`, `OnChange`, `OnClick`, `OnShortPress`,
  `OnLongPress`, `OnHold` — CLU wylicza je ze zmian `Value`, jak w prawdziwym panelu.
- **Etykieta** (`SetLabel`) w rogu przycisku, z polskimi znakami.
- **Kolorowa ikona** (`SetIconA` / `SetIconB`) na przycisku — zob. [Ikony](#5-ikony-przycisków).
- **Dioda przy przycisku**: zielona, czerwona, wyłączona; `ShowOK` / `ShowError` powodują miganie
  przez 2 s, po czym dioda wraca do poprzedniego koloru.
- **Bistabilny włączony** świeci zieloną diodą, jeśli CLU nie ustawiło jej koloru.
- **Monostabilny** świeci na zielono, gdy jest wciśnięty, a po puszczeniu gaśnie płynnie razem z
  poświatą (260 ms), więc widać też krótkie tapnięcie (chyba że CLU ustawiło kolor diody).
- **ButtonsLEDMode** 1: dioda lokalizacyjna widoczna także przy wyłączonej diodzie.
- **Podświetlenie wciśnięcia**: narożnik i poświata w rogu, gasnąca w 260 ms.

## 2. Dotyk i gesty

- **Multi-touch**: do 5 palców naraz, każda ćwiartka i każde pole boczne to osobny przycisk; palec
  zostaje przy polu, w którym zaczął.
- **Bez przypadkowych naciśnięć**: przeciągnięcie palca (> 24 px) nie jest naciśnięciem;
  naciśnięcie trafia do CLU po 80 ms bez ruchu albo przy puszczeniu (krótkie tapnięcie też
  przechodzi). Środek OLED-a reaguje tylko na gesty.
- **Gesty**: przesunięcie palcem > 80 px w górę / dół / lewo / prawo → `OnGestureUp` / `Down` /
  `Left` / `Right` w CLU. Palec, który zrobił gest, puszcza swój przycisk.
- **GestureDisplayMode**: gest pokazywany na OLED-zie przez 1 s — tekst ikony gestu z CLU albo
  nazwa kierunku.
- **Dłoń**: przyłożenie dłoni (duży dotyk: flaga GT911, kontakt ≥ `PANEL_PALM_SIZE` albo
  co najmniej `PANEL_PALM_CONTACTS` kontakty naraz) puszcza
  naciśnięcia palców i trzyma przycisk 1 aż do zdjęcia dłoni (jak palec na jego polu: krótko —
  kliknięcie, dłużej — przytrzymanie), na każdej stronie, także przy wygaszonym ekranie; reszta tego
  dotyku niczego nie naciska.
- **Czułość dotyku** podniesiona względem fabrycznej (lekkie stuknięcia opuszkiem nie giną);
  ustawiana w menuconfig.

## 3. Strony

- **3 strony** przycisków, wskaźnik strony (kropki) nad OLED-em; przyciski 13–16 (czwarta strona
  prawdziwego panelu) są w polach bocznych, widocznych zawsze.
- **Przełączanie gestem** lewo / prawo (lewo = następna), z zawijaniem 3 → 1.
- **Przełączanie z CLU**: `SetNextPage`, `SetPrevPage`, `SetPageNr` (`SetPageNr(4)` jest pomijane).
- **PageControlMode** Command (0): gest nie zmienia strony, działają tylko polecenia z CLU.

## 4. Ekran

- **Wygląd panelu RP2350** rozłożony na 800×480: ciemne tło z gradientem, narożniki z diodą
  i etykietą w każdym rogu głównego obszaru i w każdym polu bocznym (etykieta pod narożnikiem), OLED w zaokrąglonej ramce; kolory RGB565 z ditheringiem 4×4
  (gradienty bez pasów).
- **„OLED” 128×64** pośrodku, skalowany 3×, z wyglądem matrycy punktowej; CLU pisze na nim jak na
  prawdziwym panelu: `PrintText` (także `PrintFloat`), `Draw` / `DisplayContent`, `ClearScreen`.
  Font 5×7, rozmiary 1–3.
- **Komunikat `! TIMEOUT !`**, gdy CLU zacznie rysować i nie wyśle `Draw` w ciągu 1 s.
- **Pasek stanu** pod OLED-em:
  - kropka połączenia: zielona z poświatą = CLU odpytuje, bursztynowa = przydzielony adres, brak
    odpytań, szara = oczekiwanie na CLU,
  - adres RS485 albo — bez adresu — numer seryjny,
  - temperatura.
- **Polskie znaki** w etykietach i na pasku stanu (font Noto Sans Medium 19 px, wygładzany). Na
  OLED-zie (font 5×7) tekst z CLU jest transliterowany („Światło” → „Swiatlo”), `°` zachowany.
- **Bez rwania obrazu**: podwójny bufor ramki w PSRAM, przełączany w VSYNC; przerysowywany jest
  tylko zmieniony obszar.
- **Metody ekranu z CLU budzą wyświetlacz** jak `SwitchOnDisplay` (`OnDisplayOn`, `ProximityTimeout`
  liczony od nowa): `ShowOK` / `ShowError` / `SetLED*`, `PrintText`, `ClearScreen`, `Draw` /
  `DisplayContent`, zmiana strony, zmieniona etykieta lub ikona; ustawienia i buzzer nie budzą.

## 5. Ikony przycisków

- Pliki **PNG z karty SD** (FAT32) w katalogu `/icons`: ikona `lampa` → `/icons/lampa.png`.
- Prefiks `~` → **negatyw** (odwrócone kolory, przezroczystość bez zmian).
- **IconB** dla przycisku bistabilnego z `Value` = 1, w każdym innym stanie **IconA**.
- **Kolor i przezroczystość**; każdy typ koloru i głębia PNG, bez przeplotu; obraz do 96×96 px,
  wyświetlany w rozmiarze maks. 64×64 (zmniejszany z zachowaniem proporcji).
- W ćwiartce pośrodku jej szerokości, pod etykietą; w polu bocznym w lewym górnym rogu, etykieta
  pod ikoną w jednej linii, a bez etykiety ikona jest pośrodku pola.
- Wczytywanie przy pierwszym użyciu w osobnym zadaniu (ekran i magistrala nie czekają), 24 ikony
  w pamięci naraz.
- Brak karty, pliku albo błąd odczytu: ikona nie jest rysowana, a próba jej wczytania (i montowania
  karty) ponawiana jest co 30 s.

## 6. Uśpienie ekranu

- **Przyciemnienie** po `ProximityTimeout` (domyślnie 5 s, ustawiane w OM) bez dotyku: ciemna
  warstwa na całym obrazie (domyślnie 60%, menuconfig), CLU dostaje `OnDisplayOff`; ekran dalej
  czytelny, przyciski działają. Podświetlenia tej płytki nie da się ściemnić (tylko wł./wył.).
- **Wygaszenie** (podświetlenie wyłączone) po 10 s przyciemnienia — domyślnie wyłączone, włączane
  w menuconfig; TFBUS działa dalej.
- **Budzenie**: dotyk albo `SwitchOnDisplay` (i inne metody ekranu) z CLU → `OnDisplayOn`, przy
  dotyku potem `OnProximityDetect`; od razu pełna jasność.
- **Dotyk budzący wygaszony ekran nie trafia do CLU** (nie widać, czego się dotyka).
- **Ochrona LCD przed utrwaleniem obrazu**: przy przyciemnieniu i wygaszeniu obraz przesuwa się
  o 1 px po kwadracie ±2 px (najwyżej co 2 min); nigdy przy pełnej jasności.

## 7. Temperatura i dźwięk

- **Czujnik temperatury** (`PANELSENSTEMP`): wewnętrzny czujnik ESP32-S3, odczyt co 1 s, mediana
  z 5 próbek, korekta (domyślnie -14,8 °C, menuconfig), wartość wysyłana do CLU przy zmianie
  o 0,1 °C, nie częściej niż co `Sensitivity`. Czujnik mierzy układ, nie pokój: korekta zależy od
  płytki i obciążenia.
- **Buzzer**: płytka go nie ma; `Beep` z CLU jest przyjmowany (ACK), ale nic nie gra (TODO.md,
  krok 8).

## 8. Współpraca z CLU

- Działa z **prawdziwym CLU Grenton** i z
  [opengr8on-clu-esp32](https://github.com/psobiech/opengr8on-clu-esp32).
- Przedstawia się jako **SMART_PANEL_FM_4**: hwType `0x03`, fwType `3`, fwApiVer `4`.
- **Wykrywanie w OM** (DISCOVER): panel bez adresu zgłasza się sam, w jednej z 32 szczelin
  czasowych, tylko na wolnej magistrali — unikając kolizji z innymi modułami.
- **Gotowa linia do OM.LUA** i numer seryjny na konsoli przy starcie (do ręcznego dodania); numer
  seryjny także na ekranie, dopóki CLU nie nada adresu.
- **Numer seryjny** stały dla płytki (z adresu MAC, zakres `0x0f05e000..0x0f05efff`, z dala od
  prawdziwych paneli i od paneli RP2350) albo ustawiany w menuconfig.
- **Pełna obsługa adresowania**: RESET, SEEK, ADDR_ASSIGN, STATUS_POLL; VERSION_QUERY bez
  odpowiedzi, tak jak w prawdziwym panelu; RESET wysłany do panelu (unicast) zwalnia adres bez ACK;
  każda inna ramka do panelu — ACK.
- **Żadne krótkie dotknięcie nie ginie**: kolejka zmian, jedna zmiana na odpytanie, więc CLU
  zawsze widzi 1, potem 0.

## 9. Sprzęt

- **Płytka**: Waveshare ESP32-S3-Touch-LCD-4.3 — ESP32-S3 (N16R8: 16 MB flash, 8 MB PSRAM), LCD
  800×480 IPS (RGB565 równolegle), dotyk GT911, ekspander IO CH422G, RS485 (SP3485), gniazdo SD.
- **RS485**: UART1, 115200 8N1, TX GPIO 16, RX GPIO 15; transceiver z automatycznym kierunkiem.
  Podłączenie: A/B → A/B TFBUS, wspólna masa.
- **Bezpieczny start magistrali**: pin TX ustawiany w stan wysoki już w bootloaderze
  (`bootloader_components/rs485_idle`) i ponownie na początku `app_main`, zanim ruszy wyświetlacz.
- **Odpowiedź 800 µs** po zapytaniu — zgodność z ESP32 CLU, który dłużej trzyma DE.
- **Odporność na szum**: złe sumy XOR, ucięte i nieznane ramki są odrzucane; resynchronizacja
  po śmieciach; błędy UART liczone, bufor czyszczony po przepełnieniu.
- **Dwa rdzenie**: TFBUS na rdzeniu 0 (zadanie co 1 ms), wyświetlacz, dotyk i temperatura na
  rdzeniu 1 — rysowanie nie opóźnia odpowiedzi na magistrali.
- **Progi dotyku GT911** zapisywane w GT911 tylko przy zmianie (dotyk 60 / puszczenie 40,
  fabrycznie 80 / 60).
- **Bez wyświetlacza dalej działa**: błąd I2C, wyświetlacza albo dotyku jest logowany, a panel
  odpowiada CLU jako moduł TFBUS.
- **Dwie partycje OTA** (2 × 4 MB) pod aktualizację z karty SD (TODO.md, krok 7).

## 10. Czego brakuje

- Aktualizacja firmware z karty SD (krok 7), buzzer (krok 8, brak na płytce).
- Budzenie stuknięciem w obudowę (płytka nie ma IMU) — opcjonalnie czujnik zbliżenia na złączu I2C
  (krok 10).
- Wgrywanie konfiguracji stron i przycisków z OM — strony mają stały układ; nazwy stron
  i obiektów są pomijane.
- Polecenia rysowania `DrawLine`, `DrawPoint`, `DrawIcon`, `DrawBox`, `ShowButtons`.
- Czujnik zbliżenia i natężenia światła (brak na płytce; światło raportowane jako 0); gesty
  bezdotykowe zastąpione przesunięciami palcem.

## 11. Diagnostyka (konsola USB)

Log ESP-IDF na porcie USB (CH343): `<poziom> (<ms od startu>) <tag>: <treść>`, np.
`W (3550) tfbus: frame type 0x2a (6 bytes) not handled`; poziomy `I` / `W` / `E`.

- Przy starcie (`main:`): numer seryjny i linia do OM.LUA; błędy płytki (I2C, wyświetlacz, dotyk,
  temperatura).
- `rs485:` — co 5 s, jeśli przyszły nowe bajty albo linia RX była nisko: bajty, błędy UART, ramki
  dobre / złe, odpytania, wysłane ramki, adres, ostatnie odebrane bajty, próbki linii RX.
- `tfbus:` — adres, DISCOVER, zmiany trybu, etykiety, ikony, nieobsłużone ramki.
- `icons:` — montowanie karty, wczytane ikony (`/sdcard/icons/lampa.png: 48x48`) i błędy.
- `temp:` — co 30 próbek surowy odczyt i odrzucone próbki — do kalibracji.
- `touch:` — zapisane progi GT911; `ui:` — błędy podświetlenia.
- `loop:` — najdłuższy krok w ostatnich 5 s, gdy trwał ≥ 20 ms: `tfbus` (tura magistrali z
  czekaniem na blokadę panelu i odstępem odpowiedzi), `touch` (odczyt GT911), `ui` (odświeżenie
  i rysowanie ekranu).

## 12. Rozwój

### Opcje (menuconfig)

| Opcja | Domyślnie |
|---|---|
| `PANEL_SN` | `0` (z adresu MAC) |
| `PANEL_DISPLAY_DIM_PERCENT` | `60` % |
| `PANEL_DISPLAY_BLANK` | wyłączone |
| `PANEL_DISPLAY_BLANK_AFTER_S` | `10` s |
| `PANEL_TOUCH_LEVEL` / `PANEL_TOUCH_LEAVE_LEVEL` | `60` / `40` |
| `PANEL_PALM_SIZE` | `165` |
| `PANEL_PALM_BY_CONTACTS` / `PANEL_PALM_CONTACTS` | włączone / `3` |
| `PANEL_TEMPERATURE_OFFSET_DECI` | `-148` (-14,8 °C) |

### Testy i narzędzia

- **Testy hosta** (`test/host/`) z zaślepkami ESP-IDF, pod AddressSanitizer/UBSan; pokrycie linii
  ≥ 95% w CI.
- Ekran renderowany w testach przez prawdziwe LVGL i sprawdzany po pikselach.
- **Podgląd UI na PC** (`make -C test/host preview`) — zrzuty ekranu do README (`docs/`), ten sam
  kod UI i LVGL co firmware.
- Każda wysłana ramka sprawdzana parserem ESP32 CLU (`external/clu-esp32`).
- Logika panelu i protokół (`components/panel_core`) skopiowane z panelu RP2350.
- Generator fontu UI: `tools/gen_fonts.sh` (lv_font_conv).
- Dekoder PNG ikon (`components/panel_core/png_icon.c`) z testami i plikami testowymi
  (`tools/gen_png_fixtures.py`) skopiowany z panelu RP2350.
