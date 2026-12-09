# opengr8on-smartpanel-esp32 — emulator Grenton SMART_PANEL_FM_4

Wersja na RP2350 / RP2350 version: [opengr8on-smartpanel-rp2350](https://github.com/psobiech/opengr8on-smartpanel-rp2350)

| Połączony z CLU (przycisk „Rolety” wciśnięty) | Czeka na CLU (bez adresu, strona 2) |
|---|---|
| ![Panel połączony z CLU](docs/screenshot_online.png) | ![Panel czekający na CLU](docs/screenshot_waiting.png) |

Zrzuty z renderera na hoście (`make -C test/host preview`): ten sam kod UI (`main/ui.c`,
`main/ui_draw.c`) i to samo LVGL co firmware.

> **Uwaga / Note:** Dokumentacja, opisy protokołów i zachowanie firmware w tym repozytorium mogą
> zawierać błędy, nieścisłości lub domysły. Nie gwarantujemy ich dokładności ani kompletności.
> Oprogramowanie jest dostarczane bez żadnej gwarancji — zob. [Zastrzeżenie prawne](#zastrzeżenie-prawne).
>
> Documentation, protocol descriptions and firmware behaviour in this repository may contain errors,
> inaccuracies, or guesswork. No guarantee of accuracy or completeness is provided. The software
> comes with no warranty — see [Disclaimer](#disclaimer).

Firmware dla płytki **[Waveshare ESP32-S3-Touch-LCD-4.3](https://docs.waveshare.com/ESP32-S3-Touch-LCD-4.3)**
(dotykowy LCD 800×480, RS485), który na magistrali TFBUS udaje moduł **Grenton SMART_PANEL_FM_4**.
Współpracuje z prawdziwym CLU Grenton oraz z
[opengr8on-clu-esp32](https://github.com/psobiech/opengr8on-clu-esp32). Odpowiednik
[opengr8on-smartpanel-rp2350](https://github.com/psobiech/opengr8on-smartpanel-rp2350) na ESP32:
te same funkcje i ten sam wygląd ekranu, większy ekran i polskie znaki. Opis protokołu:
`docs/TFBUS.md` i `docs/TFBUS_SMART_PANEL_FM_4.md` w
[opengr8on-node](https://github.com/psobiech/opengr8on-node).

Lista funkcji: [FEATURES.md](FEATURES.md). Plan i stan prac: [TODO.md](TODO.md).

## Projekt

Ekran odwzorowuje panel w nowoczesnej formie (wygląd panelu RP2350, rozłożony na 800×480):

- **„OLED” 128×64** pośrodku głównego obszaru (680×480, po lewej), skalowany 3× z wyglądem matrycy punktowej.
  CLU rysuje na nim tekst i grafikę tak jak na prawdziwym panelu (`PrintText`, `Draw`), fontem
  bitmapowym 5×7.
- **Cztery ćwiartki dotykowe** strony zajmują cały główny obszar, łącznie z obszarem OLED. Każda ma w
  rogu delikatny narożnik, etykietę przycisku (z CLU, z polskimi znakami) i zieloną/czerwoną
  diodę. Wciśnięta ćwiartka podświetla narożnik i poświatę w rogu.
- **Cztery kwadratowe pola boczne** w kolumnie po prawej (120×120 każde): przyciski `PANEL_BUTTON`
  13–16, widoczne zawsze, na każdej stronie; narożnik z diodą w prawym górnym rogu, etykieta pod nim
  (do 2 linii).
- **Ikony przycisków** (IconA / IconB) z karty SD: w ćwiartce pośrodku między etykietą a końcem pasa
  narożnika, w polu bocznym w lewym górnym rogu (etykieta pod nią w jednej linii) — zob.
  [Ikony przycisków](#ikony-przycisków).
- **Strony**: przesunięcie palcem w lewo/prawo (> 80 px) przełącza stronę; 3 strony × 4 przyciski =
  `PANEL_BUTTON` 1–12 (czwartą stronę prawdziwego panelu zastępują pola boczne). Wskaźnik strony
  jest nad OLED-em.
- **Pasek stanu** pod OLED-em: połączenie z CLU, adres RS485, temperatura; dopóki CLU nie nada
  adresu — numer seryjny.

Panel, tak jak prawdziwy, nie wysyła zdarzeń przycisków — zgłasza tylko zmiany `Value`
(naciśnięty / puszczony), a zdarzenia (`OnSwitchOn`, `OnSwitchOff`, `OnChange`, `OnClick`,
`OnShortPress`, `OnLongPress`, `OnHold`) wylicza z nich CLU. Tryb przycisku (`Mode`) stosuje panel:
bistabilny przełącza `Value` przy każdym naciśnięciu, zablokowany nic nie zgłasza.

Logika panelu i protokół TFBUS (`components/panel_core`) pochodzą z panelu RP2350 — to ta część,
która musi się zgadzać z prawdziwym panelem (sprawdzona na prawdziwym CLU i zrzutach magistrali).
Tabela obsługiwanych ramek, braki i nierozpoznane polecenia: sekcja „Kompletność” w
[README panelu RP2350](https://github.com/psobiech/opengr8on-smartpanel-rp2350#kompletność);
obowiązuje także tutaj.

Struktura:

| Katalog | Zawartość |
|---|---|
| `components/panel_core` | logika panelu i protokół TFBUS (`panel_core.c`), dekoder PNG ikon (`png_icon.c`), czyste C bez zależności od sprzętu |
| `main/` | firmware: start i numer seryjny (`main.c`), RS485 (`panel_bus.c`), ekspander IO (`ch422g.c`), LCD + LVGL (`display.c`), UI (`ui_model.c`, `ui.c`, `ui_draw.c`), ikony z karty SD (`icons.c`), dotyk (`gt911.c`, `touch.c`), temperatura (`temperature.c`), raport przestojów (`loop_stats.c`), opcje (`Kconfig.panel`) |
| `bootloader_components/rs485_idle` | hook bootloadera: TX RS485 w stanie wysokim, zanim ruszy cokolwiek innego |
| `test/host/` | testy na PC |
| `fonts/`, `tools/` | font Noto Sans Medium i jego generator do LVGL (`gen_fonts.sh`); generator plików PNG do testów (`gen_png_fixtures.py`) |
| `external/clu-esp32` | submoduł; testy używają z niego parsera ramek CLU |
| `external/puff` | dekompresor deflate z zlib (dekoder PNG ikon) |

## Sprzęt

- **[Waveshare ESP32-S3-Touch-LCD-4.3](https://docs.waveshare.com/ESP32-S3-Touch-LCD-4.3)** —
  ESP32-S3 (N16R8), LCD 800×480 IPS, dotyk GT911, ekspander IO CH422G, RS485 (SP3485), gniazdo SD.
  Brakuje w porównaniu z płytką RP2350: IMU (budzenie stuknięciem), buzzera i ściemniania
  podświetlenia.
- **Magistrala TFBUS** z CLU: prawdziwe CLU Grenton albo
  [ESP32 CLU](https://github.com/psobiech/opengr8on-clu-esp32).
- Przewód do RS485: **A/B płytki → A/B TFBUS, wspólna masa**. Terminator 120 Ω tylko na końcu
  magistrali (pola J1 2–3 na płytce).
- Zasilanie zgodnie z [dokumentacją Waveshare](https://docs.waveshare.com/ESP32-S3-Touch-LCD-4.3).
- Kabel USB (port z CH343) do wgrania firmware i podglądu logów.

## Budowanie

Wymagania: **ESP-IDF 6.1** (projekt budowany na 6.1.1), git. Przy pierwszym budowaniu component
manager pobiera LVGL i `esp_lvgl_port` (`main/idf_component.yml`, wersje w `dependencies.lock`).

```bash
git clone --recurse-submodules https://github.com/psobiech/opengr8on-smartpanel-esp32.git
cd opengr8on-smartpanel-esp32   # w istniejącym klonie: git submodule update --init

. /opt/esp-idf/export.sh        # ścieżka do Twojej instalacji ESP-IDF
idf.py menuconfig               # opcjonalnie, zob. "Konfiguracja"
idf.py build flash monitor
```

Opcje panelu są w głównym menu `menuconfig`; ustawienia ESP-IDF i komponentów w podmenu
„Advanced (ESP-IDF)”.

### Gotowe obrazy

CI (GitHub Actions, workflow **Firmware**) buduje firmware przy każdym pushu na `develop`;
artefakt `opengr8on-smartpanel-esp32` zawiera:

- `opengr8on-smartpanel-esp32-full.bin` — pełny obraz od adresu `0x0` (pierwsza instalacja przez
  USB),
- `opengr8on-smartpanel-esp32.bin` — sam obraz aplikacji (aktualizacja),
- osobne obrazy z `flash_args`, `.elf` (do dekodowania zrzutów awarii) i `VERSION`.

Tagi `v*` publikują wydanie: `opengr8on-smartpanel-esp32-<tag>-full.bin`, `-<tag>.bin` i `.zip`
z całym artefaktem.

Wgrywanie pełnego obrazu (Python 3, `pip install "esptool>=5"`):

```bash
esptool --chip esp32s3 -p /dev/ttyUSB0 write-flash 0x0 opengr8on-smartpanel-esp32-full.bin
```

Jeśli esptool nie może się połączyć: przytrzymaj **BOOT**, naciśnij i puść **RESET**, puść BOOT.

Fonty UI (`main/ui_font_noto_19.c`: pasek stanu, `main/ui_font_noto_24.c`: etykiety przycisków; Noto Sans Medium, SIL Open Font License 1.1) są w repo.
Do ponownego wygenerowania: `tools/gen_fonts.sh` (wymaga `lv_font_conv`).

## Konfiguracja

| Opcja (menuconfig) | Domyślnie | Znaczenie |
|---|---|---|
| Serial number | `0` | numer seryjny TFBUS; `0` = z adresu MAC, w zakresie `0x0f05e000..0x0f05efff` |
| Display sleep → Dim level | `60` % | o ile ciemniejszy jest ekran po `ProximityTimeout` bez dotyku |
| Display sleep → Blank the display | wyłączone | wyłączenie podświetlenia po przyciemnieniu |
| Display sleep → Blank after | `10` s | od początku przyciemnienia |
| Touch → GT911 touch / leave level | `60` / `40` | progi dotyku (niżej = czulej); zapisywane w GT911 tylko przy zmianie |
| Touch → Palm: contact size | `165` | kontakt co najmniej tak duży (jednostki GT911) to też dłoń (opuszki 19..37, cały kciuk 125..170, dłoń 56..153) |
| Touch → Palm: several contacts at once / contacts | włączone / `3` | dłoń (flaga dużego dotyku GT911, kontakt ≥ rozmiaru wyżej, a przy włączonej opcji też tyle kontaktów naraz) trzyma przycisk 1 aż do jej zdjęcia; wyłączone: można nacisnąć naraz tyle pól, ile palców. Wykryta dłoń trafia do logu (`touch: palm ...`), a każdy dotyk po zdjęciu z największym kontaktem, liczbą kontaktów i flagą GT911 (`touch: touch ended ...`) |
| Temperature → Offset | `-148` (×0,1 °C) | korekta wewnętrznego czujnika ESP32-S3 |

Wewnętrzny czujnik temperatury mierzy układ, nie pokój. Korektę najlepiej ustalić z termometrem
obok panelu po ok. 30 min pracy (log `temp: raw …` co 30 s).

### Magistrala

115200 8N1, UART1: TX GPIO 16, RX GPIO 15. Transceiver na płytce sam przełącza kierunek (brak pinu
DE): nadaje, gdy TX jest nisko. Odpowiedź wychodzi 800 µs po zapytaniu — szybsza kolidowała z
ESP32 CLU, które jeszcze trzymało DE, i pierwsze bajty ginęły.

Pin TX jest ustawiany w stan wysoki już w bootloaderze (`bootloader_components/rs485_idle`) i
ponownie jako pierwsza rzecz w `app_main`. Zostaje czas od resetu do hooka bootloadera (bootrom)
oraz tryb programowania (download mode), gdy TX nie jest sterowany — prawdziwe moduły Grenton na
tej samej magistrali mogą wtedy stracić adres. Do sprawdzenia oscyloskopem; jeśli trzeba, pomaga
rezystor pull-up 4,7–10 kΩ z GPIO 16 do 3V3 (jak w panelu RP2350).

Sam obraz aplikacji (`.bin`, aktualizacja) nie zmienia bootloadera: hook instaluje dopiero pełny
obraz (`-full.bin` albo `idf.py flash`).

### Ikony przycisków

IconA / IconB z `PANEL_BUTTON` (`SetIconA` / `SetIconB`, nazwa do 16 znaków, łącznie z `~`) to pliki PNG na
karcie SD (FAT32; exFAT nie) w katalogu `icons`: ikona `lampa` → `/icons/lampa.png`, `~lampa` → ten sam
plik w negatywie (odwrócone kolory, przezroczystość bez zmian). Jak w panelu RP2350:

- przycisk bistabilny włączony (`Value` = 1): IconB, jeśli ustawiona, w każdym innym stanie IconA,
- obraz do 96×96 px, wyświetlany najwyżej 64×64 (większe zmniejszane z zachowaniem proporcji),
  dowolny typ koloru i głębia PNG, bez przeplotu (interlace), w kolorze i z przezroczystością,
- w ćwiartce ikona jest pośrodku jej szerokości, między etykietą a końcem pasa narożnika; w polu
  bocznym w lewym górnym rogu, obok narożnika, a etykieta pod nią mieści się w jednej linii (bez
  etykiety ikona jest pośrodku pola),
- etykieta (Label) nie zależy od ikony; brakujący plik po prostu nie jest rysowany (przyczyna na USB).

Kartę montuje i pliki czyta osobne zadanie (rdzeń 1), więc ani ekran, ani magistrala nie czekają na
kartę; ikona pojawia się kilka–kilkadziesiąt ms po ustawieniu. W pamięci (PSRAM) mieszczą się 24 ikony
naraz (wymieniane te dawno niewidoczne). Ikona widoczna na ekranie, której nie udało się wczytać
(brak karty, brak pliku, błąd odczytu), jest próbowana ponownie co 30 s — także montowanie karty.
Zmieniony plik już wczytanej ikony pojawi się po restarcie. Na USB: `I (…) icons:
/sdcard/icons/lampa.png: 48x48` albo przyczyna błędu. OLED-a ikony nie zmieniają.

Gniazdo jest podłączone jak do SPI (MOSI 11, SCK 12, MISO 13, CS na ekspanderze, EXIO4), ale karta
pracuje w trybie SD 1-bit (kontroler SDMMC: CMD 11, CLK 12, D0 13), a EXIO4 (D3) jest trzymane
wysoko — jak w panelu RP2350 (SDIO). Sprawdzone z kartą 8 GB; karta 32 GB, działająca w panelu
RP2350, nie odpowiadała tu w żadnym trybie (`sdmmc_card_init failed (0x107)`) — przy takim błędzie
warto spróbować innej karty.

### Dodanie panelu do CLU

Panel przedstawia się jako hwType `0x03`, fwType `3`, fwApiVer `4`. Numer seryjny i linia do OM.LUA
są wypisywane przy starcie na konsoli; numer seryjny (dziesiętnie) widać też na ekranie, dopóki CLU
nie nada adresu.

- **Ręcznie (ESP32 CLU)** — dopisz moduł i obiekty do OM.LUA, np.:
  ```lua
  mm_252043555 = OBJECT:new(2, 0x0f05e123, 0x03, "0f05e123")
  PAN0001 = OBJECT:new(29, mm_252043555, 0, "PAN0001")
  PBU0001 = OBJECT:new(30, mm_252043555, 0, "PBU0001")   -- przycisk 1 (kanał 0)
  ```
- **Wykrywanie** — panel bez adresu odpowiada na rozgłoszenie DISCOVER (`0x08`) swoim SN i typem.
  ESP32 CLU dopisuje go do listy modułów, a wykrywanie CLU w OM / „Clear CLU” pokazuje go jako nowy
  SMART_PANEL_FM_4 i zapisuje do OM.LUA. Prawdziwe CLU Grenton wysyła DISCOVER tylko przy
  wykrywaniu w OM i przy „Clear CLU”.

## Testy

Wymagania: `gcc` z AddressSanitizer/UBSan, `make`, `python3` (raport pokrycia). Submoduł
`external/clu-esp32` musi być pobrany, a LVGL z `managed_components/` (jednorazowo
`idf.py reconfigure`).

```bash
make -C test/host test                       # testy na hoście (binarki w test/host/out/)
make -C test/host coverage FAIL_UNDER=95     # pokrycie (gcov); VERBOSE=1 = niepokryte linie
make -C test/host preview                    # zrzuty ekranu do README -> docs/screenshot_*.png (zlib)
```

`make coverage` zapisuje też `test/host/out/coverage/summary.md` (tabela Markdown) i `coverage.json`.
CI wymaga co najmniej 95% pokrycia linii.

Kod z `main/` test dołącza przez `#include`, z zaślepkami ESP-IDF z `test/host/stubs/` (same
deklaracje; atrapy sprzętu definiuje każdy test). Testy hosta nie sprawdzają RGB LCD, I2C, UART
ani czujnika na prawdziwym sprzęcie.

Test sprawdza na hoście:

- logikę panelu (`test_panel`): wykrywanie, adresowanie, odpytania, diody, OLED, strony, gesty,
  uśpienie ekranu; każda wysłana ramka przechodzi przez parser ramek ESP32 CLU,
- łącze RS485 (`test_bus`): odstęp odpowiedzi, odczyt w kawałkach, błędy UART, kolejka nadawania,
  statystyki,
- start (`test_main`), ekspander IO (`test_ch422g`), LCD (`test_display`), hook bootloadera
  (`test_rs485_idle`),
- dekoder PNG (`test_png`): każdy typ koloru i głębia, filtry wierszy, przezroczystość, skalowanie,
  negatyw, błędy i uszkodzone pliki (`fixtures/`, z `tools/gen_png_fixtures.py`),
- pamięć ikon (`test_icons`): karta jako katalog na PC, brak / utrata karty i ponowienie, nazwy
  plików od CLU, błędy plików, wymiana ikon niewidocznych,
- ekran (`test_ui_model`, `test_ui`): renderowany przez prawdziwe LVGL i sprawdzany po pikselach —
  układ, poświata i jej wygasanie, ikony, przerysowywanie tylko zmienionych obszarów, przyciemnienie,
  wygaszenie, przesuwanie obrazu, glify fontu dla wszystkich znaków etykiet,
- dotyk (`test_gt911`, `test_touch`): progi GT911, tapnięcie, przytrzymanie, przeciągnięcie, gesty,
  kilka palców, środek OLED tylko dla gestów, połykanie budzącego dotyku, dłoń (przycisk 1),
- temperaturę (`test_temperature`) i raport przestojów (`test_loop_stats`).

## Licencje

Kod źródłowy projektu jest objęty licencją [AGPLv3](LICENSE.txt), z wyjątkiem komponentów
zewnętrznych wymienionych niżej.

- `fonts/NotoSans-Medium.ttf` i wygenerowane z niego `main/ui_font_noto_19.c`, `main/ui_font_noto_24.c` — font Noto Sans,
  [SIL Open Font License 1.1](fonts/OFL.txt).
- `external/puff` — puff (Mark Adler, z zlib), licencja zlib (nagłówek `puff.h`).
- LVGL (licencja MIT) i `esp_lvgl_port` (Apache 2.0), pobierane przez component manager.

Opisy protokołów, na których opiera się firmware, pochodzą z
[opengr8on-node](https://github.com/psobiech/opengr8on-node) (dokumentacja: CC BY-SA 4.0).

## Zastrzeżenie prawne

Projekt nie jest popierany przez, bezpośrednio powiązany z, utrzymywany, autoryzowany ani
sponsorowany przez Grenton Sp. z o.o. ani Waveshare.

Użycie jakichkolwiek nazw handlowych lub znaków towarowych służy wyłącznie celom identyfikacyjnym i
referencyjnym i nie implikuje żadnego związku z właścicielem znaku towarowego ani jego marką
produktową.

Wszelkie nazwy produktów, logotypy, marki i inne znaki towarowe lub obrazy wymienione na tej stronie
stanowią własność ich odpowiednich właścicieli.

Korzystanie z tego oprogramowania — w tym podłączanie urządzenia z tym firmware do magistrali
TF-Bus i CLU Grenton — może naruszać warunki gwarancji urządzeń Grenton. Użytkownik ponosi
wyłączną odpowiedzialność za ocenę zgodności z warunkami gwarancji producenta przed użyciem tego
oprogramowania z urządzeniami objętymi gwarancją.

Zdarzenia przycisków z panelu mogą w CLU sterować fizycznymi urządzeniami (przekaźniki, rolety,
oświetlenie). Błędy w oprogramowaniu, sprzęcie lub konfiguracji mogą spowodować nieoczekiwane
zdarzenia i załączenie lub wyłączenie obwodów. Nie używaj go do sterowania obwodami, od których
zależy bezpieczeństwo ludzi lub mienia. Instalację elektryczną powinna wykonywać osoba z
odpowiednimi uprawnieniami.

Oprogramowanie jest dostarczane w stanie „takim, jaki jest” (as-is), bez jakichkolwiek gwarancji,
wyraźnych ani dorozumianych, w tym między innymi bez gwarancji przydatności handlowej, przydatności
do określonego celu ani nienaruszania praw osób trzecich. O ile wyraźnie nie zaznaczono inaczej,
osoba która powiązała utwór z niniejszą adnotacją nie udziela żadnych gwarancji dotyczących tego
utworu i zrzeka się odpowiedzialności za wszelkie sposoby jego użycia, w najszerszym zakresie
dopuszczalnym przez obowiązujące prawo.

---

### Licenses

Project source code is licensed under [AGPLv3](LICENSE.txt), except for the third-party components
listed below.

- `fonts/NotoSans-Medium.ttf` and `main/ui_font_noto_19.c`, `main/ui_font_noto_24.c` generated from it — Noto Sans font,
  [SIL Open Font License 1.1](fonts/OFL.txt).
- `external/puff` — puff (Mark Adler, from zlib), zlib licence (`puff.h` header).
- LVGL (MIT licence) and `esp_lvgl_port` (Apache 2.0), downloaded by the component manager.

Protocol descriptions the firmware is based on come from
[opengr8on-node](https://github.com/psobiech/opengr8on-node) (documentation: CC BY-SA 4.0).

### Disclaimer

This project is not endorsed by, directly affiliated with, maintained, authorized, or sponsored by
Grenton Sp. z o.o. or Waveshare.

The use of any trade name or trademark is for identification and reference purposes only and does
not imply any association with the trademark holder of their product brand.

Any product names, logos, brands, and other trademarks or images featured or referred to within this
page are the property of their respective trademark holders.

Use of this software — including connecting a device running this firmware to the TF-Bus and to a
Grenton CLU — may void the warranty of your Grenton devices. It is solely your responsibility to
evaluate whether using this software with warranted hardware complies with the manufacturer's
warranty terms.

Button events from this panel may control physical equipment through the CLU (relays, roller
shutters, lighting). Bugs in the software, hardware or configuration may cause unexpected events and
switch circuits on or off. Do not use it to control circuits on which the safety of people or
property depends. Electrical installation work should be done by a qualified person.

This software is provided "as-is", without warranty of any kind, express or implied, including but
not limited to the warranties of merchantability, fitness for a particular purpose, and
non-infringement. Unless expressly stated otherwise, the person who associated a work with this deed
makes no warranties about the work, and disclaims liability for all uses of the work, to the fullest
extent permitted by applicable law.
