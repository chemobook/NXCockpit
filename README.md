# NXCockpit

Monitoring and overclock control for a modded Nintendo Switch from another device on the same Wi-Fi.
Приборы и управление разгоном Switch с другого устройства в той же сети Wi-Fi.

**Сайт, загрузка и инструкция / Website, downloads and guide: https://chemobook.github.io/NXCockpit/**

[Русский](#по-русски) · [English](#english)

---

## По-русски

NXCockpit состоит из программы на приставке и клиентов, которые с ней разговаривают по [протоколу](PROTOCOL.md).

| Часть | Что это | Состояние |
|---|---|---|
| [`switch/`](switch/) | **swmon**, фоновая программа (sysmodule) на Switch | версия 0.8.0 |
| [`cardputer/`](cardputer/) | карманный пульт на Cardputer ADV | версия 0.6.0 |
| [`web/`](web/) | страница в браузере | чтение проверено на приставке (файл с диска, Chrome); изменения не проверены |

### Что умеет программа на приставке

- Частоты ЦП, ГП и ОЗУ, загрузка, напряжения, температуры, вентилятор, батарея, FPS (если стоит SaltyNX), запущенная игра.
- Сведения о железе: speedo, iddq, тип памяти.
- Чтение и запись игровых профилей Horizon OC, временная частота до перезагрузки.
- Файлы читов для запущенной игры читает Atmosphère: `/atmosphere/contents/<Title ID>/cheats/<Build ID>.txt`.
- Снимок рабочих настроек (`config.ini`, `hoc.kip`, `hekate_ipl.ini`) на SD-карту.
- С версии 0.4.4: геймпады (номер игрока, Bluetooth или USB, заряд), блок питания, сеть, высота рендера и частота экрана, переключатели принудительного USB 3.0 и автозапуска.
- С версии 0.5.0: перезагрузка и выключение приставки с пульта.
- С версии 0.6.0: [андервольт с безопасным откатом](#андервольт).

### Андервольт

Та же частота при меньшем напряжении: меньше нагрев и расход. Настраивается ползунками на Cardputer (экспертный режим, клавиша `U`) или на вкладке «Андервольт» локальной страницы, где есть пояснения, порядок настройки и проверка стабильности.

Менять можно уровни UV ЦП, минимальные напряжения ЦП и ГП, таблицу UV ГП и сдвиг напряжения ГП. Horizon OC хранит их в `hoc.kip`, поэтому они действуют после перезагрузки. Безопасность устроена так:

1. «Пробовать»: swmon записывает новые значения и запоминает старые. За одну пробу в сторону меньшего напряжения можно сделать только небольшой шаг.
2. Приставка перезагружается и работает на новых значениях. swmon при запуске сразу возвращает на карту старые.
3. Всё хорошо: «Оставить». Зависло, вылетело, перезагрузилось: включите снова, старые значения уже на месте.

Если приставка не доходит до запуска swmon, загрузите её в hekate пунктом без `kip1` (в UltraNX это Safe Mode): swmon вернёт значения. Запасной путь: скопировать папки `atmosphere` и `config` из `/config/swmon/uv/restore/` в корень SD-карты на компьютере. Нужен автозапуск swmon.

Кнопки «Загрузить заводские» (значения самого Horizon OC) и «Загрузить как было» (что стояло до NXCockpit) только переставляют ползунки. С неизвестной версией Horizon OC программа ничего не меняет.

### Что нужно

- Switch с Atmosphère и [Horizon OC](https://github.com/Horizon-OC/Horizon-OC). Запись профилей работает только с API Horizon OC версии 2; с другой версией программа только читает.
- Проверено на одной приставке: Switch OLED, прошивка 23.5.0, Atmosphère 1.12.2, Horizon OC 2.6.1, и на одном Cardputer ADV (swmon 0.5.0, прошивка 0.3.3). На других моделях и версиях не проверялось. Засыпание приставки во время игры и собственная сеть Cardputer отдельно не проверены.

> **Осторожно.** Разгон может вызвать зависания, перегрев и порчу данных. Всё на свой риск. Сделайте резервную копию SD-карты и NAND.

### Установка

1. Скачайте [`switch/release/exefs.nsp`](switch/release/exefs.nsp) или соберите сами (ниже).
2. Положите на SD-карту:
   - `/atmosphere/contents/0100000000005357/exefs.nsp`
   - `/atmosphere/contents/0100000000005357/toolbox.json` (из папки [`switch/`](switch/))
3. Запустите **swmon** из оверлея ovlSysmodules. Проще поставить ZIP с [сайта](https://chemobook.github.io/NXCockpit/ru/): в нём swmon запускается сам вместе с приставкой.
4. Откройте `http://switchmon.local:8765/api/v1/info` (или по IP приставки).

Удалить: стереть папку `/atmosphere/contents/0100000000005357/` и, если нужно, `/config/swmon/`. Журнал: `/config/swmon/log.txt`.

### Безопасность

- Чтение доступно всем в вашей сети. Любое изменение требует сопряжения: его подтверждают на самой приставке (зажать ZL+ZR и нажать −).
- Связь идёт по обычному HTTP без шифрования. Не используйте в общих и чужих сетях.
- Нажатие на приставке подтверждает **последний** запрос на сопряжение. Сопрягайте только в доверенной сети.
- Частоты принимаются только из списка Horizon OC (и стандартной сетки частот для профилей), ЦП и ГП не выше встроенных пределов. Для ОЗУ отдельного предела нет.
- Перед изменением профиля сохраняется копия в `/config/swmon/backup/`. Напряжения программа меняет только через пробу андервольта (см. выше).

---

### Память

Потолок частоты, тайминги t1–t8, VDD2 и VDDQ, DVB, максимум SoC и HP Mode с той же пробой на один запуск: на Cardputer клавиша `M` (экспертный режим), в браузере вкладка «Память». Неверные настройки памяти могут испортить файлы, нужна резервная копия. На приставке проверены проба одного напряжения памяти и отмена; смена частоты и таймингов не проверялась (swmon 0.7.0, только Mariko).

**Подробности о приставке (swmon 0.8.0).** В браузере кнопка «Подробнее» в верхней карточке показывает сопряжённой странице серийные номера, адреса, карту памяти, встроенную память и геймпады. На приставке пока не проверено.

## English

NXCockpit is a program on the console plus clients that talk to it over a small [protocol](PROTOCOL.md).

| Part | What it is | State |
|---|---|---|
| [`switch/`](switch/) | **swmon**, a background program (sysmodule) on the Switch | version 0.8.0 |
| [`cardputer/`](cardputer/) | pocket remote on Cardputer ADV | version 0.6.0 |
| [`web/`](web/) | the same in a browser | reading tested on a console (file from disk, Chrome); changes not tested |

**The sysmodule** reports CPU/GPU/RAM clocks, load, voltages, temperatures, fan, battery, FPS (with SaltyNX) and the running game; reads and writes Horizon OC game profiles; sets temporary clocks; restarts or turns off the console; saves a snapshot of working settings; and tries undervolt settings safely.

Cheat files for the running game are read by Atmosphère from `/atmosphere/contents/<Title ID>/cheats/<Build ID>.txt`.

**Past the lock screen (swmon 0.6.3).** After a cold start the Switch waits on its lock screen even with Screen Lock off, and a docked console that gets no press sleeps and leaves the network. swmon can press HOME for you (never A, which could start a game), through a virtual controller that exists only for those seconds. It always does so after a restart asked over Wi-Fi and while an undervolt trial is under way; for every other start turn on “Skip lock screen” in the Cardputer settings (`POST /api/v1/unlock {"enabled": true}`). Needs swmon autostart.

**Undervolt (swmon 0.6.0).** CPU UV levels, CPU and GPU minimum voltages, the GPU UV table and offset, set with sliders on the Cardputer (expert mode, key `U`) or on the Undervolt tab of the local page, which also explains them. They live in `hoc.kip` and apply after a restart, so a change is a one-boot trial: swmon writes the new values, puts the old ones back on the card as soon as the console has started on the new ones, and keeps them only when you press Keep. A freeze or restart therefore returns to the old values. If the console does not reach swmon, start it from a hekate entry without `kip1`, or copy `atmosphere` and `config` from `/config/swmon/uv/restore/` to the root of the SD card. Needs swmon autostart. Two buttons move the sliders to Horizon OC's own values or to what the console had before; an unknown Horizon OC version is left alone.

**Console details (swmon 0.8.0).** In the browser, **Details** in the top card shows serial numbers, addresses, memory card, built-in storage and controllers to a paired page only. Not yet checked on a console.

**Memory (swmon 0.7.0, Mariko).** RAM clock ceiling, timings t1–t8, VDD2/VDDQ, DVB, SoC maximum and HP mode, with the same one-boot trial (Cardputer key `M`, expert mode; Memory tab in the browser). Wrong memory settings can damage files; have a backup. On a console only a trial of one memory voltage and its cancel were checked; clock and timing changes were not.

**Requirements:** Atmosphère and [Horizon OC](https://github.com/Horizon-OC/Horizon-OC). Tested on one console and one Cardputer ADV only: Switch OLED, firmware 23.5.0, Atmosphère 1.12.2, Horizon OC 2.6.1 (swmon 0.5.0, firmware 0.3.3). Sleep in the middle of a game and the Cardputer's own network were not tested separately.

> **Warning.** Overclocking can cause crashes, overheating and data loss. Use at your own risk and back up your SD card and NAND.

**Install:** put [`exefs.nsp`](switch/release/exefs.nsp) and `switch/toolbox.json` into `/atmosphere/contents/0100000000005357/`, then start **swmon** from ovlSysmodules (the ZIP from the [website](https://chemobook.github.io/NXCockpit/) starts it by itself at boot). Check `http://switchmon.local:8765/api/v1/info`.

**Security:** anyone on your network can read; changes require pairing confirmed with buttons on the console (hold ZL+ZR, press −). Plain HTTP, so use trusted networks only. A button press approves the latest pairing request.

---

## Сборка / Build

```sh
cd switch
docker run --rm -v "$PWD":/src -w /src devkitpro/devkita64 make   # -> swmon.nsp, install as exefs.nsp
```

Без приставки / without a console:

```sh
make -C switch/host && (cd switch/host && ./swmon-host)   # the real network code with fake data
python3 switch/mock/swmon_mock.py                          # Python mock, no build
```

## Сайт / Website

`docs/` — GitHub Pages, собирается из `site/`: `python3 site/build.py`; экраны Cardputer рисует `python3 site/screens/render.py` (код прошивки и настоящие показания). / `docs/` is built by `site/build.py`; `site/screens/render.py` redraws the Cardputer screens with the firmware's own drawing code and real readings. [ESP Web Tools](https://github.com/esphome/esp-web-tools) 10.5.2 (Apache-2.0) is bundled in `docs/vendor/`.

## Лицензия / License

[GPL-2.0](LICENSE). `switch/third_party/hocclk/` is the service client from [Horizon-OC](https://github.com/Horizon-OC/Horizon-OC) (GPL-2.0, based on sys-clk), unmodified.

Проект не связан с Nintendo и не одобрен ею. Not affiliated with or endorsed by Nintendo.
