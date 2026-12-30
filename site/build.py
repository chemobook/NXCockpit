#!/usr/bin/env python3
"""Builds the GitHub Pages site into ../docs. Texts for all languages are here: python3 site/build.py
The newest cardputer/release/nxcockpit-cardputer-adv-X.Y.Z.bin goes into the web installer and
switch/release/exefs.nsp into the SD card ZIP. Screens live in docs/shots/ (taken from a real Cardputer)."""
import glob, html, json, os, re, shutil, zipfile

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..")
DOCS = os.path.join(ROOT, "docs")
BASE = "https://chemobook.github.io/NXCockpit/"
REPO = "https://github.com/chemobook/NXCockpit"
FIRMWARE = max(glob.glob(os.path.join(ROOT, "cardputer", "release", "nxcockpit-cardputer-adv-*.bin")),
               key=lambda f: [int(x) for x in re.findall(r"\d+", os.path.basename(f))])
VERSION = re.search(r"-(\d+\.\d+\.\d+)\.bin$", FIRMWARE).group(1)
M5CODE = "YVB6TG"
M5BURNER = "https://burner.m5stack.com/" + M5CODE
LANGS = {"en": "English", "ru": "Русский", "es": "Español", "de": "Deutsch", "fr": "Français", "zh": "中文"}

T = {}
T["en"] = dict(
    title="NXCockpit: your Switch dashboard on a Cardputer",
    desc="Nintendo Switch overclock and monitoring: a free open-source remote for Atmosphère and Horizon OC. Clocks, temperatures, FPS and graphs on an M5Stack Cardputer ADV or in a browser.",
    h1="Your Switch,<br>at a glance", lead="Nintendo Switch overclock and monitoring: clocks, temperatures and graphs on a Cardputer. Over your own Wi-Fi.",
    offline="Offline dashboard", keys="Press the arrow keys on the drawing",
    graphs="Graphs", g_load="CPU and GPU load", g_temp="Memory and temperature", g_power="Temperature and battery flow",
    g_note="A graph covers 1, 2 or 5 minutes; P pauses it. The sharp step is the moment the game was closed.",
    web="No Cardputer? Use a browser", web_text="One file. Opens from disk, needs no internet, only your Wi-Fi.",
    web_get="Download the page", web_how="Open the file and type the console's IP address (on the Switch: System Settings › Internet).",
    setup="Setup", need="What you need", need_list=["A Switch already running Atmosphère and Horizon OC", "M5Stack Cardputer ADV and a USB-C cable that carries data, not only power", "Both on one Wi-Fi network"],
    cp="Cardputer: flash the firmware", cp_steps=["Open this page in Chrome or Edge on a computer.", "Switch the Cardputer off. Hold its <b>G0</b> button, plug the cable into the computer, then let go.", "Press <b>Flash</b> below and pick the Cardputer in the window that opens."],
    cp_btn="Flash", cp_bin="Download .bin", cp_bad="This browser cannot flash. Use Chrome or Edge on a computer, or download the .bin.", cp_m5="Or with M5Burner: open the NXCockpit page, or enter the share code", cp_pro="For experts, from the command line:",
    con="Connect", con_steps=["On the Cardputer choose the language, then your home Wi-Fi (2.4 GHz).", "Console not found? Press <b>S</b>, choose <b>Switch IP</b> and type the console's address (on the Switch: System Settings › Internet).", "To change clocks, link the two once: press <b>S</b> › <b>Control</b>, then on the Switch hold <b>ZL+ZR</b> and press <b>−</b>."], allkeys="All keys",
    safe="Risks and what was tested", risk="Overclocking can cause crashes, overheating and data loss. Back up the SD card and the console's memory (NAND) first. The connection is not encrypted: use it only on your own network.",
    tested="Tested on one Switch OLED (firmware 23.5.0, Atmosphère 1.12.2, Horizon OC 2.6.1) and one Cardputer ADV: home Wi-Fi, automatic search, typed address, pairing, live readings, manual clocks, automatic clock control (governor) off, saving a game profile, gamepads, start with the console, power-off and restart. Not tested yet: sleep in the middle of a game, the Cardputer's own network. Updating the Cardputer resets its settings.",
    uv_h='Simple mode, undervolt and memory', uv_p='Simple mode shows everything as bars, no megahertz to remember. Expert mode (key <b>V</b>) has the numbers and undervolt (key <b>U</b>).', uv_a='Simple overview', uv_b='Undervolt', uv_c='Trial running', uv_note='A new voltage works for one start only. If all is well you keep it; after a freeze or restart the old one is back. Explanations and the same sliders are on the browser page.', uv_tested='Undervolt, checked on the same console: a trial and keeping it, return to the old values after a restart and through hekate Safe Mode, one level of CPU undervolt with a few minutes of play. Not checked: recovery from a real freeze, undervolt from the browser on a console, other voltage settings lowered, long play. The browser page or the remote can also get the console past its lock screen after a restart.',
    mem_p='There is also memory tuning (key <b>M</b>): clock ceiling, timings and voltages, with the same one-start trial.', mem_a='Memory', mem_note='Wrong memory settings can damage files: make a backup of the SD card and the console first.', mem_tested='Memory tuning, checked on the same console: a trial of one memory voltage, return to the old value and cancel. Not checked: changing the memory clock or timings, keeping memory values, recovery from a freeze.',
    rm="Something wrong? How to remove", rm_text="Console does not start? Put the SD card into a computer and delete the folder <code>atmosphere/contents/0100000000005357</code>. That also removes the program; delete <code>config/swmon</code> too if you like.",
    hero_sw='Download for Switch', hero_cp='Cardputer', sw='Install on the Switch', sw_get='Download for Switch (ZIP)', sw_steps=['Download the ZIP on a computer and open it.', "Insert the console's SD card into the computer.", 'From the ZIP, copy the folder <code>0100000000005357</code> into <code>atmosphere/contents</code> on the card. Copy only this folder, do not replace the whole <code>atmosphere</code> folder.', 'Put the card back and turn the console on. Done: NXCockpit starts by itself.'], sw_tree='Where it goes on the card', sw_noreader='No card reader? Connect the console by cable and in hekate open Tools › USB Tools › SD Card.',
    thanks="The whole project became possible thanks to", legal="Not affiliated with Nintendo or M5Stack.")
T["ru"] = dict(
    title="NXCockpit: приборы Switch на Cardputer",
    desc="Разгон и мониторинг Nintendo Switch: бесплатный открытый пульт для прошитой приставки с Atmosphère и Horizon OC. Частоты, температуры, FPS и графики на M5Stack Cardputer ADV или в браузере.",
    h1="Вся Switch<br>на ладони", lead="Разгон и мониторинг Nintendo Switch: частоты, температуры и графики на Cardputer. По вашему Wi-Fi.",
    offline="Пульт без интернета", keys="Нажимайте стрелки на рисунке",
    graphs="Графики", g_load="Загрузка ЦП и ГП", g_temp="Память и температура", g_power="Температура и ток батареи",
    g_note="График показывает 1, 2 или 5 минут, клавиша P ставит паузу. Резкая ступенька — момент, когда закрыли игру.",
    web="Нет Cardputer? Хватит браузера", web_text="Один файл. Открывается с диска, интернет не нужен, только ваш Wi-Fi.",
    web_get="Скачать страницу", web_how="Откройте файл и впишите IP-адрес приставки (на Switch: Системные настройки › Интернет).",
    setup="Установка", need="Что нужно", need_list=["Switch, где уже стоят Atmosphère и Horizon OC", "M5Stack Cardputer ADV и кабель USB-C, который передаёт данные, а не только заряжает", "Оба устройства в одной сети Wi-Fi"],
    cp="Cardputer: прошить", cp_steps=["Откройте эту страницу на компьютере в Chrome или Edge.", "Выключите Cardputer. Зажмите на нём кнопку <b>G0</b>, подключите кабель к компьютеру и отпустите кнопку.", "Нажмите ниже <b>Прошить</b> и выберите Cardputer в открывшемся окне."],
    cp_btn="Прошить", cp_bin="Скачать .bin", cp_bad="Этот браузер не прошивает. Откройте Chrome или Edge на компьютере или скачайте .bin.", cp_m5="Или через M5Burner: откройте страницу NXCockpit или введите код", cp_pro="Для опытных, из командной строки:",
    con="Подключить", con_steps=["На Cardputer выберите язык, затем домашний Wi-Fi (2,4 ГГц).", "Приставка не нашлась? Нажмите <b>S</b>, выберите <b>Адрес консоли</b> и впишите адрес приставки (на Switch: Системные настройки › Интернет).", "Чтобы менять частоты, один раз свяжите устройства: <b>S</b> › <b>Управление</b>, затем на Switch зажмите <b>ZL+ZR</b> и нажмите <b>−</b>."], allkeys="Все клавиши",
    safe="Риски и что проверено", risk="Разгон может вызвать зависания, перегрев и порчу данных. Сначала сделайте копию SD-карты и памяти приставки (NAND). Связь не зашифрована: пользуйтесь только в своей сети.",
    tested="Проверено на одной Switch OLED (прошивка 23.5.0, Atmosphère 1.12.2, Horizon OC 2.6.1) и одном Cardputer ADV: домашний Wi-Fi, автопоиск, ввод адреса, сопряжение, живые данные, ручные частоты, отключение автоматической регулировки частот (governor), запись в профиль игры, геймпады, запуск вместе с приставкой, выключение и перезагрузка. Ещё не проверено: сон приставки посреди игры и собственная сеть Cardputer. Обновление Cardputer сбрасывает настройки.",
    uv_h='Простой режим, андервольт и память', uv_p='В простом режиме всё показано полосками, мегагерцы помнить не нужно. В экспертном (клавиша <b>V</b>) есть цифры и андервольт (клавиша <b>U</b>).', uv_a='Простой обзор', uv_b='Андервольт', uv_c='Идёт проба', uv_note='Новое напряжение действует один запуск. Всё хорошо — оставляете; после зависания или перезагрузки возвращается старое. Пояснения и такие же ползунки есть на странице в браузере.', uv_tested='Андервольт проверен на той же приставке: проба и сохранение, возврат старых значений после перезагрузки и через Safe Mode в hekate, одна ступень UV процессора и несколько минут игры. Не проверены: восстановление после настоящего зависания, андервольт из браузера на приставке, понижение других настроек, долгая игра. После перезагрузки приставка может сама проходить экран блокировки.',
    mem_p='Там же есть настройка памяти (клавиша <b>M</b>): потолок частоты, тайминги и напряжения, с той же пробой на один запуск.', mem_a='Память', mem_note='Неверные настройки памяти могут испортить файлы: сначала сделайте копию карты и памяти приставки.', mem_tested='Настройка памяти проверена на той же приставке: проба одного напряжения памяти, возврат старого значения и отмена. Не проверены: смена частоты и таймингов, сохранение настроек памяти, восстановление после зависания.',
    rm="Что-то не так? Как удалить", rm_text="Приставка не включается? Вставьте SD-карту в компьютер и удалите папку <code>atmosphere/contents/0100000000005357</code>. Этим же удаляется и сама программа; при желании сотрите и <code>config/swmon</code>.",
    hero_sw='Скачать для приставки', hero_cp='Cardputer', sw='Установить на приставку', sw_get='Скачать для приставки (ZIP)', sw_steps=['Скачайте ZIP на компьютер и откройте его.', 'Вставьте SD-карту приставки в компьютер.', 'Из ZIP скопируйте папку <code>0100000000005357</code> на карту, в <code>atmosphere/contents</code>. Только эту папку: всю папку <code>atmosphere</code> не заменяйте.', 'Верните карту и включите приставку. Готово: NXCockpit запускается сам.'], sw_tree='Куда это должно попасть на карте', sw_noreader='Нет картридера? Подключите приставку кабелем и в hekate откройте Tools › USB Tools › SD Card.',
    thanks="Весь проект состоялся благодаря", legal="Не связано с Nintendo и M5Stack.")
T["es"] = dict(
    title="NXCockpit: tu Switch en una Cardputer",
    desc="Overclock y monitorización de Nintendo Switch: mando libre para una consola con Atmosphère y Horizon OC. Frecuencias, temperaturas, FPS y gráficas en M5Stack Cardputer ADV o en el navegador.",
    h1="Tu Switch,<br>de un vistazo", lead="Overclock y monitor de Nintendo Switch: frecuencias, temperaturas y gráficas en una Cardputer. Por tu Wi-Fi.",
    offline="Panel sin internet", keys="Pulsa las flechas del dibujo",
    graphs="Gráficas", g_load="Carga de CPU y GPU", g_temp="Memoria y temperatura", g_power="Temperatura y corriente",
    g_note="Cada gráfico abarca 1, 2 o 5 minutos; P lo pausa. El salto brusco es el momento en que se cerró el juego.",
    web="¿Sin Cardputer? Usa el navegador", web_text="Un solo archivo. Se abre desde el disco, sin internet, solo tu Wi-Fi.",
    web_get="Descargar la página", web_how="Abre el archivo y escribe la IP de la consola (en la Switch: Configuración de la consola › Internet).",
    setup="Instalación", need="Qué necesitas", need_list=["Una Switch con Atmosphère y Horizon OC", "M5Stack Cardputer ADV y un cable USB-C que transmita datos, no solo carga", "Ambos en la misma Wi-Fi"],
    cp="Cardputer: grabar el firmware", cp_steps=["Abre esta página en Chrome o Edge en un ordenador.", "Apaga la Cardputer. Mantén su botón <b>G0</b>, conecta el cable al ordenador y suelta.", "Pulsa abajo <b>Grabar</b> y elige la Cardputer en la ventana que se abre."],
    cp_btn="Grabar", cp_bin="Descargar .bin", cp_bad="Este navegador no puede grabar. Usa Chrome o Edge en un ordenador, o descarga el .bin.", cp_m5="O con M5Burner: abre la página de NXCockpit o introduce el código", cp_pro="Para expertos, desde la línea de comandos:",
    con="Conectar", con_steps=["En la Cardputer elige el idioma y tu Wi-Fi de casa (2,4 GHz).", "¿No encuentra la consola? Pulsa <b>S</b>, elige <b>Switch IP</b> y escribe su dirección (en la Switch: Configuración de la consola › Internet).", "Para cambiar frecuencias, vincula los dos una vez: <b>S</b> › <b>Control</b> y en la Switch mantén <b>ZL+ZR</b> y pulsa <b>−</b>."], allkeys="Todas las teclas",
    safe="Riesgos y pruebas", risk="El overclock puede causar cuelgues, sobrecalentamiento y pérdida de datos. Antes haz copia de la SD y de la memoria de la consola (NAND). La conexión no va cifrada: úsala solo en tu propia red.",
    tested="Probado en una Switch OLED (firmware 23.5.0, Atmosphère 1.12.2, Horizon OC 2.6.1) y una Cardputer ADV: Wi-Fi doméstico, búsqueda automática, dirección escrita, emparejado, lecturas en vivo, frecuencias manuales, control automático de frecuencias (governor) apagado, guardar el perfil de un juego, mandos, arranque con la consola, apagado y reinicio. Sin probar: reposo en mitad de un juego y la red propia de la Cardputer. Actualizar la Cardputer borra sus ajustes.",
    uv_h='Modo simple, undervolt y memoria', uv_p='El modo simple lo muestra todo con barras, sin megahercios. El modo experto (tecla <b>V</b>) tiene las cifras y el undervolt (tecla <b>U</b>).', uv_a='Vista simple', uv_b='Undervolt', uv_c='Prueba en curso', uv_note='Un voltaje nuevo vale para un solo arranque. Si va bien, lo guardas; tras un cuelgue o un reinicio vuelve el anterior. La página del navegador tiene los mismos controles y explicaciones.', uv_tested='Undervolt probado en la misma consola: prueba y guardado, vuelta a los valores anteriores al reiniciar y con Safe Mode de hekate, un nivel de undervolt de CPU con unos minutos de juego. Sin probar: un cuelgue real, undervolt desde el navegador en una consola, bajar otros voltajes, partidas largas. Tras reiniciar, la consola puede pasar sola la pantalla de bloqueo.',
    mem_p='También se ajusta la memoria (tecla <b>M</b>): frecuencia máxima, tiempos y voltajes, con la misma prueba de un solo arranque.', mem_a='Memoria', mem_note='Unos ajustes de memoria erróneos pueden dañar archivos: haz antes una copia de la tarjeta y de la consola.', mem_tested='Memoria probada en la misma consola: prueba de un voltaje de memoria, vuelta al valor anterior y cancelación. Sin probar: cambiar la frecuencia o los tiempos, guardar ajustes de memoria, recuperación tras un cuelgue.',
    rm="¿Algo va mal? Cómo desinstalar", rm_text="¿La consola no arranca? Pon la tarjeta SD en un ordenador y borra la carpeta <code>atmosphere/contents/0100000000005357</code>. Así también se desinstala el programa; si quieres, borra además <code>config/swmon</code>.",
    hero_sw='Descargar para Switch', hero_cp='Cardputer', sw='Instalar en la Switch', sw_get='Descargar para Switch (ZIP)', sw_steps=['Descarga el ZIP en un ordenador y ábrelo.', 'Pon la tarjeta SD de la consola en el ordenador.', 'Del ZIP, copia la carpeta <code>0100000000005357</code> a <code>atmosphere/contents</code> en la tarjeta. Solo esa carpeta: no sustituyas toda la carpeta <code>atmosphere</code>.', 'Vuelve a poner la tarjeta y enciende la consola. Listo: NXCockpit arranca solo.'], sw_tree='Dónde va en la tarjeta', sw_noreader='¿Sin lector de tarjetas? Conecta la consola por cable y en hekate abre Tools › USB Tools › SD Card.',
    thanks="Todo el proyecto fue posible gracias a", legal="Sin relación con Nintendo ni M5Stack.")
T["de"] = dict(
    title="NXCockpit: deine Switch auf dem Cardputer",
    desc="Nintendo Switch übertakten und überwachen: freie Fernbedienung für eine Konsole mit Atmosphère und Horizon OC. Takte, Temperaturen, FPS und Diagramme auf M5Stack Cardputer ADV oder im Browser.",
    h1="Deine Switch<br>im Blick", lead="Nintendo Switch übertakten und überwachen: Takte, Temperaturen und Diagramme auf dem Cardputer. Über dein WLAN.",
    offline="Offline-Anzeige", keys="Drück die Pfeiltasten in der Zeichnung",
    graphs="Diagramme", g_load="CPU- und GPU-Last", g_temp="Speicher und Temperatur", g_power="Temperatur und Akkustrom",
    g_note="Ein Graph zeigt 1, 2 oder 5 Minuten; P hält ihn an. Die scharfe Stufe ist der Moment, in dem das Spiel beendet wurde.",
    web="Kein Cardputer? Browser reicht", web_text="Eine Datei. Öffnet von der Festplatte, ohne Internet, nur dein WLAN.",
    web_get="Seite herunterladen", web_how="Datei öffnen und die IP-Adresse der Konsole eingeben (an der Switch: Systemeinstellungen › Internet).",
    setup="Einrichtung", need="Du brauchst", need_list=["Eine Switch mit Atmosphère und Horizon OC", "M5Stack Cardputer ADV und ein USB-C-Kabel, das Daten überträgt, nicht nur lädt", "Beide im selben WLAN"],
    cp="Cardputer: Firmware flashen", cp_steps=["Diese Seite in Chrome oder Edge am Computer öffnen.", "Cardputer ausschalten. Taste <b>G0</b> gedrückt halten, Kabel an den Computer anschließen, dann loslassen.", "Unten auf <b>Flashen</b> drücken und im Fenster den Cardputer wählen."],
    cp_btn="Flashen", cp_bin=".bin laden", cp_bad="Dieser Browser kann nicht flashen. Nimm Chrome oder Edge am Computer oder lade die .bin.", cp_m5="Oder mit M5Burner: die NXCockpit-Seite öffnen oder den Freigabecode eingeben", cp_pro="Für Fortgeschrittene, über die Kommandozeile:",
    con="Verbinden", con_steps=["Am Cardputer die Sprache wählen, dann dein WLAN zu Hause (2,4 GHz).", "Konsole nicht gefunden? <b>S</b> drücken, <b>Switch IP</b> wählen und die Adresse eingeben (an der Switch: Systemeinstellungen › Internet).", "Um Takte zu ändern, beide einmal koppeln: <b>S</b> › <b>Control</b>, dann an der Switch <b>ZL+ZR</b> halten und <b>−</b> drücken."], allkeys="Alle Tasten",
    safe="Risiken und Tests", risk="Übertakten kann Abstürze, Überhitzung und Datenverlust verursachen. Vorher SD-Karte und Konsolenspeicher (NAND) sichern. Die Verbindung ist unverschlüsselt: nur im eigenen Netz nutzen.",
    tested="Getestet mit einer Switch OLED (Firmware 23.5.0, Atmosphère 1.12.2, Horizon OC 2.6.1) und einem Cardputer ADV: Heim-WLAN, automatische Suche, eingegebene Adresse, Koppeln, Live-Werte, manuelle Takte, automatische Taktregelung (Governor) aus, Spielprofil speichern, Gamepads, Start mit der Konsole, Ausschalten und Neustart. Noch nicht getestet: Ruhemodus mitten im Spiel, eigenes Netz des Cardputers. Ein Update setzt seine Einstellungen zurück.",
    uv_h='Einfacher Modus, Undervolting und Speicher', uv_p='Der einfache Modus zeigt alles als Balken, ohne Megahertz. Der Expertenmodus (Taste <b>V</b>) hat die Zahlen und Undervolting (Taste <b>U</b>).', uv_a='Einfache Übersicht', uv_b='Undervolting', uv_c='Test läuft', uv_note='Eine neue Spannung gilt für einen Start. Läuft alles gut, behältst du sie; nach Hänger oder Neustart gilt wieder die alte. Die Browserseite hat dieselben Regler mit Erklärungen.', uv_tested='Undervolting auf derselben Konsole geprüft: Test und Behalten, Rückkehr zu den alten Werten nach Neustart und über den hekate Safe Mode, eine Stufe CPU-Undervolting mit einigen Minuten Spiel. Nicht geprüft: ein echter Absturz, Undervolting vom Browser an einer Konsole, andere Spannungen senken, langes Spielen. Nach einem Neustart kann die Konsole den Sperrbildschirm selbst überspringen.',
    mem_p='Auch der Speicher lässt sich einstellen (Taste <b>M</b>): höchster Takt, Timings und Spannungen, mit demselben Test für einen Start.', mem_a='Speicher', mem_note='Falsche Speichereinstellungen können Dateien beschädigen: vorher SD-Karte und Konsole sichern.', mem_tested='Speichereinstellungen auf derselben Konsole geprüft: Test einer Speicherspannung, Rückkehr zum alten Wert und Abbruch. Nicht geprüft: Takt oder Timings ändern, Speicherwerte behalten, Wiederherstellung nach einem Absturz.',
    rm="Probleme? Entfernen", rm_text="Die Konsole startet nicht? SD-Karte in den Computer stecken und den Ordner <code>atmosphere/contents/0100000000005357</code> löschen. Damit ist auch das Programm entfernt; auf Wunsch zusätzlich <code>config/swmon</code> löschen.",
    hero_sw='Für die Switch laden', hero_cp='Cardputer', sw='Auf der Switch installieren', sw_get='Für die Switch laden (ZIP)', sw_steps=['ZIP am Computer herunterladen und öffnen.', 'SD-Karte der Konsole in den Computer stecken.', 'Aus dem ZIP den Ordner <code>0100000000005357</code> auf die Karte nach <code>atmosphere/contents</code> kopieren. Nur diesen Ordner: nicht den ganzen Ordner <code>atmosphere</code> ersetzen.', 'Karte wieder einsetzen und Konsole einschalten. Fertig: NXCockpit startet von selbst.'], sw_tree='Wohin es auf der Karte gehört', sw_noreader='Kein Kartenleser? Konsole per Kabel anschließen und in hekate Tools › USB Tools › SD Card öffnen.',
    thanks="Das ganze Projekt wurde möglich dank", legal="Keine Verbindung zu Nintendo oder M5Stack.")
T["fr"] = dict(
    title="NXCockpit : votre Switch sur un Cardputer",
    desc="Overclocking et suivi de la Nintendo Switch : télécommande libre pour une console sous Atmosphère et Horizon OC. Fréquences, températures, FPS et graphiques sur M5Stack Cardputer ADV ou dans le navigateur.",
    h1="Votre Switch<br>d'un coup d'œil", lead="Overclocking et suivi de la Nintendo Switch : fréquences, températures et graphiques sur un Cardputer. Par votre Wi-Fi.",
    offline="Tableau hors ligne", keys="Appuyez sur les flèches du dessin",
    graphs="Graphiques", g_load="Charge CPU et GPU", g_temp="Mémoire et température", g_power="Température et courant",
    g_note="Un graphique couvre 1, 2 ou 5 minutes ; P le met en pause. La marche nette est le moment où le jeu a été fermé.",
    web="Pas de Cardputer ? Le navigateur suffit", web_text="Un seul fichier. S'ouvre depuis le disque, sans internet, juste votre Wi-Fi.",
    web_get="Télécharger la page", web_how="Ouvrez le fichier et saisissez l'adresse IP de la console (sur la Switch : Paramètres de la console › Internet).",
    setup="Installation", need="Il vous faut", need_list=["Une Switch avec Atmosphère et Horizon OC", "M5Stack Cardputer ADV et un câble USB-C qui transmet les données, pas seulement la charge", "Les deux sur le même Wi-Fi"],
    cp="Cardputer : flasher", cp_steps=["Ouvrez cette page dans Chrome ou Edge sur ordinateur.", "Éteignez le Cardputer. Maintenez son bouton <b>G0</b>, branchez le câble à l'ordinateur, puis relâchez.", "Appuyez ci-dessous sur <b>Flasher</b> et choisissez le Cardputer dans la fenêtre."],
    cp_btn="Flasher", cp_bin="Télécharger .bin", cp_bad="Ce navigateur ne peut pas flasher. Utilisez Chrome ou Edge sur ordinateur, ou téléchargez le .bin.", cp_m5="Ou avec M5Burner : ouvrez la page NXCockpit ou saisissez le code de partage", cp_pro="Pour les experts, en ligne de commande :",
    con="Connecter", con_steps=["Sur le Cardputer, choisissez la langue puis le Wi-Fi de la maison (2,4 GHz).", "Console introuvable ? Appuyez sur <b>S</b>, choisissez <b>Switch IP</b> et saisissez son adresse (sur la Switch : Paramètres de la console › Internet).", "Pour modifier les fréquences, associez les deux une fois : <b>S</b> › <b>Control</b>, puis sur la Switch maintenez <b>ZL+ZR</b> et appuyez sur <b>−</b>."], allkeys="Toutes les touches",
    safe="Risques et essais", risk="L'overclocking peut provoquer plantages, surchauffe et perte de données. Sauvegardez d'abord la carte SD et la mémoire de la console (NAND). La connexion n'est pas chiffrée : uniquement sur votre propre réseau.",
    tested="Testé sur une Switch OLED (firmware 23.5.0, Atmosphère 1.12.2, Horizon OC 2.6.1) et un Cardputer ADV : Wi-Fi domestique, recherche automatique, adresse saisie, appairage, mesures en direct, fréquences manuelles, réglage automatique des fréquences (governor) coupé, enregistrement d'un profil de jeu, manettes, démarrage avec la console, extinction et redémarrage. Pas encore testé : mise en veille en plein jeu, réseau propre du Cardputer. Une mise à jour efface ses réglages.",
    uv_h='Mode simple, undervolt et mémoire', uv_p="Le mode simple montre tout en barres, sans mégahertz. Le mode expert (touche <b>V</b>) a les chiffres et l'undervolt (touche <b>U</b>).", uv_a='Vue simple', uv_b='Undervolt', uv_c='Essai en cours', uv_note="Une nouvelle tension ne vaut que pour un démarrage. Si tout va bien, vous la gardez ; après un gel ou un redémarrage, l'ancienne revient. La page du navigateur a les mêmes curseurs et des explications.", uv_tested="Undervolt testé sur la même console : essai puis conservation, retour aux anciennes valeurs après redémarrage et via le Safe Mode de hekate, un cran d'undervolt CPU avec quelques minutes de jeu. Non testé : un vrai gel, l'undervolt depuis le navigateur sur une console, la baisse d'autres tensions, de longues parties. Après un redémarrage, la console peut passer seule l'écran de verrouillage.",
    mem_p='On règle aussi la mémoire (touche <b>M</b>) : fréquence maximale, timings et tensions, avec le même essai sur un seul démarrage.', mem_a='Mémoire', mem_note="De mauvais réglages mémoire peuvent abîmer des fichiers : sauvegardez d'abord la carte et la console.", mem_tested="Mémoire testée sur la même console : essai d'une tension mémoire, retour à l'ancienne valeur et annulation. Non testé : changer la fréquence ou les timings, conserver des réglages mémoire, récupération après un gel.",
    rm="Un problème ? Désinstallation", rm_text="La console ne démarre pas ? Mettez la carte SD dans un ordinateur et supprimez le dossier <code>atmosphere/contents/0100000000005357</code>. Cela désinstalle aussi le programme ; supprimez également <code>config/swmon</code> si vous le souhaitez.",
    hero_sw='Télécharger pour Switch', hero_cp='Cardputer', sw='Installer sur la Switch', sw_get='Télécharger pour Switch (ZIP)', sw_steps=['Téléchargez le ZIP sur un ordinateur et ouvrez-le.', "Insérez la carte SD de la console dans l'ordinateur.", 'Depuis le ZIP, copiez le dossier <code>0100000000005357</code> dans <code>atmosphere/contents</code> sur la carte. Ce dossier seulement : ne remplacez pas tout le dossier <code>atmosphere</code>.', "Remettez la carte et allumez la console. C'est fait : NXCockpit démarre tout seul."], sw_tree='Où le placer sur la carte', sw_noreader='Pas de lecteur de cartes ? Branchez la console par câble et, dans hekate, ouvrez Tools › USB Tools › SD Card.',
    thanks="Tout le projet a vu le jour grâce à", legal="Sans lien avec Nintendo ni M5Stack.")
T["zh"] = dict(
    title="NXCockpit：Cardputer 上的 Switch 仪表盘",
    desc="Nintendo Switch 超频与监控：开源免费的遥控器，适用于装有 Atmosphère 和 Horizon OC 的主机。在 M5Stack Cardputer ADV 或浏览器上查看频率、温度、FPS 和曲线。",
    h1="Switch 状态<br>一眼看清", lead="Nintendo Switch 超频与监控：频率、温度和曲线，显示在 Cardputer 上。走你自己的 Wi-Fi。",
    offline="离线面板", keys="点击图上的方向键",
    graphs="曲线图", g_load="CPU 与 GPU 负载", g_temp="内存与温度", g_power="温度与电池电流",
    g_note="曲线图显示 1、2 或 5 分钟，按 P 暂停。陡降处是游戏关闭的时刻。",
    web="没有 Cardputer？用浏览器", web_text="单个文件。从本地打开，无需互联网，只需你的 Wi-Fi。",
    web_get="下载页面", web_how="打开文件，输入主机的 IP 地址（在 Switch 上：设置 › 互联网）。",
    setup="安装步骤", need="需要什么", need_list=["已运行 Atmosphère 和 Horizon OC 的 Switch", "M5Stack Cardputer ADV 和能传数据（不只是充电）的 USB-C 线", "两者在同一 Wi-Fi"],
    cp="Cardputer：刷写固件", cp_steps=["在电脑的 Chrome 或 Edge 中打开本页。", "将 Cardputer 关机。按住它的 <b>G0</b> 键，把线插到电脑上，然后松开。", "点击下方的<b>刷写</b>按钮，在弹出的窗口中选择 Cardputer。"],
    cp_btn="刷写", cp_bin="下载 .bin", cp_bad="此浏览器无法刷写。请用电脑上的 Chrome 或 Edge，或下载 .bin。", cp_m5="也可以用 M5Burner 安装：打开 NXCockpit 页面，或输入分享码", cp_pro="高级用户可用命令行：",
    con="连接", con_steps=["在 Cardputer 上选择语言，再选家里的 Wi-Fi（2.4 GHz）。", "找不到主机？按 <b>S</b>，选择 <b>Switch IP</b>，输入主机地址（在 Switch 上：设置 › 互联网）。", "要修改频率，需先配对一次：<b>S</b> › <b>Control</b>，然后在 Switch 上按住 <b>ZL+ZR</b> 再按 <b>−</b>。"], allkeys="全部按键",
    safe="风险与测试范围", risk="超频可能导致死机、过热和数据丢失。请先备份 SD 卡和主机存储（NAND）。连接未加密，只在自己的网络中使用。",
    tested="仅在一台 Switch OLED（固件 23.5.0、Atmosphère 1.12.2、Horizon OC 2.6.1）和一台 Cardputer ADV 上测试：家用 Wi-Fi、自动搜索、手动地址、配对、实时数据、手动频率、关闭自动调频（governor）、保存游戏配置、手柄、随主机启动、关机与重启。尚未测试：游戏中途休眠、Cardputer 自建网络。更新固件会清除其设置。",
    uv_h='简单模式、降压与内存', uv_p='简单模式用进度条显示一切，无需记住频率。专家模式（按 <b>V</b>）显示数值并提供降压（按 <b>U</b>）。', uv_a='简单总览', uv_b='降压', uv_c='试运行中', uv_note='新电压只在一次启动中生效。一切正常就保留；死机或重启后恢复原值。浏览器页面有同样的滑块和说明。', uv_tested='降压已在同一台主机上测试：试运行与保留、重启后及通过 hekate Safe Mode 恢复原值、CPU 降压一级并游戏几分钟。未测试：真实死机后的恢复、在主机上用浏览器降压、降低其他电压、长时间游戏。重启后主机可自动跳过锁屏。',
    mem_p='专家模式下还可调节内存（按 <b>M</b>）：最高频率、时序和电压，同样只试运行一次启动。', mem_a='内存', mem_note='错误的内存设置可能损坏文件：请先备份存储卡和主机。', mem_tested='内存设置已在同一台主机上测试：试运行一项内存电压、恢复原值、取消。未测试：更改频率或时序、保留内存设置、死机后的恢复。',
    rm="出问题了？如何删除", rm_text="主机无法开机？把 SD 卡插到电脑上，删除文件夹 <code>atmosphere/contents/0100000000005357</code>。这样程序也就卸载了；如需要，可一并删除 <code>config/swmon</code>。",
    hero_sw='下载 Switch 版', hero_cp='Cardputer', sw='安装到 Switch', sw_get='下载 Switch 版 (ZIP)', sw_steps=['在电脑上下载 ZIP 并打开。', '把主机的 SD 卡插入电脑。', '把 ZIP 里的 <code>0100000000005357</code> 文件夹复制到卡上的 <code>atmosphere/contents</code> 中。只复制这个文件夹，不要替换整个 <code>atmosphere</code> 文件夹。', '把卡装回主机并开机。完成：NXCockpit 会自动启动。'], sw_tree='它在卡上的位置', sw_noreader='没有读卡器？用数据线连接主机，在 hekate 中打开 Tools › USB Tools › SD Card。',
    thanks="整个项目得以实现，要感谢", legal="与 Nintendo、M5Stack 无关。")

# Titles and keywords for search engines
for _lang, (_title, _keys) in {'en': ('NXCockpit: Nintendo Switch monitor and overclock remote for Cardputer ADV', 'NXCockpit, Cardputer ADV firmware, Nintendo Switch monitor, Switch overclock, Horizon OC, Atmosphere, M5Stack'), 'ru': ('NXCockpit: мониторинг и разгон Nintendo Switch с Cardputer ADV — прошивка', 'NXCockpit, прошивка Cardputer ADV, мониторинг Nintendo Switch, разгон Switch, Horizon OC, Atmosphere, M5Stack, скачать'), 'es': ('NXCockpit: monitor y overclock de Nintendo Switch con Cardputer ADV', 'NXCockpit, firmware Cardputer ADV, monitor Nintendo Switch, overclock Switch, Horizon OC, M5Stack'), 'de': ('NXCockpit: Nintendo Switch überwachen und übertakten mit Cardputer ADV', 'NXCockpit, Cardputer ADV Firmware, Nintendo Switch Monitor, Switch übertakten, Horizon OC, M5Stack'), 'fr': ('NXCockpit : moniteur et overclocking Nintendo Switch avec Cardputer ADV', 'NXCockpit, firmware Cardputer ADV, moniteur Nintendo Switch, overclocking Switch, Horizon OC, M5Stack'), 'zh': ('NXCockpit：用 Cardputer ADV 监控和超频 Nintendo Switch', 'NXCockpit, Cardputer ADV 固件, Switch 监控, Switch 超频, Horizon OC, M5Stack')}.items():
    T[_lang].update(title=_title, kw=_keys)

CSS = """:root{--bg:#07080c;--fg:#eef1f6;--mut:#8f99ab;--card:#10131b;--line:#1e2431;--acc:#d7ff3a;--blue:#338ced;--violet:#9887ef;--teal:#00a888;--orange:#e76624}
*{box-sizing:border-box}html{scroll-behavior:smooth}
body{margin:0;background:var(--bg);color:var(--fg);font:17px/1.55 system-ui,-apple-system,"Segoe UI",Roboto,Arial,sans-serif;overflow-x:hidden}
.w{max-width:1080px;margin:0 auto;padding:0 22px}a{color:var(--acc)}
header .w{display:flex;justify-content:space-between;align-items:center;min-height:68px;gap:12px}
.logo{font-weight:800;letter-spacing:.14em;color:var(--fg);text-decoration:none;font-size:15px}
nav{display:flex;gap:16px;align-items:center;font-size:14px}nav a{color:var(--mut);text-decoration:none}
select{font:inherit;background:var(--card);color:var(--fg);border:1px solid var(--line);border-radius:9px;padding:5px 8px}
.hero{display:grid;grid-template-columns:1fr 1.05fr;gap:44px;align-items:center;padding:40px 0 76px;position:relative}
.hero::before{content:"";position:absolute;inset:-160px 0 0 30%;background:radial-gradient(closest-side,rgba(51,140,237,.2),transparent);pointer-events:none}
.hero>*{position:relative;min-width:0}
h1{font-size:clamp(40px,7vw,68px);line-height:1.04;letter-spacing:-.035em;margin:0 0 18px}
h2{font-size:clamp(26px,4vw,36px);letter-spacing:-.025em;line-height:1.15;margin:0 0 26px}
.lead{font-size:20px;color:var(--mut);margin:0 0 28px;max-width:26em}
.btns{display:flex;gap:12px;flex-wrap:wrap}
.btn{display:inline-block;background:var(--acc);color:#10130a;border:1px solid var(--acc);border-radius:999px;padding:12px 24px;font:700 15px/1.3 inherit;font-family:inherit;text-decoration:none;cursor:pointer}
.btn.alt{background:transparent;color:var(--fg);border-color:#384053}
section{padding:64px 0;border-top:1px solid var(--line)}
.adv{display:block;width:100%;height:auto;filter:drop-shadow(0 26px 34px rgba(0,0,0,.6))}
.adv .t{font-family:system-ui,-apple-system,"Segoe UI",Roboto,Arial,sans-serif;font-weight:800;text-anchor:middle}.adv .t:not([fill]){fill:#1c1e24}
.btnkey{cursor:pointer;outline:none}.btnkey:active .cap{fill:#f26a21}.btnkey:hover>rect:first-child,.btnkey:focus-visible>rect:first-child{fill-opacity:.2}
.lcd{background:#000;border:1px solid #2a303c;border-radius:14px;padding:10px;box-shadow:0 20px 40px rgba(0,0,0,.45)}
.lcd img{display:block;width:100%;height:auto;aspect-ratio:16/9;border-radius:6px}
.lcd.big{max-width:440px;margin:22px auto 0}.big img{cursor:pointer}
.hint{text-align:center;color:var(--mut);font-size:13px;margin:14px 0 0}
.three{display:grid;grid-template-columns:repeat(3,1fr);gap:22px}
.mini{margin:0;min-width:0}.mini figcaption{text-align:center;margin-top:14px;font-weight:650}
.thanks{color:var(--fg);font-size:18px}
.note{color:var(--mut);text-align:center;margin:26px auto 0;max-width:40em;font-size:15px}
.web{display:grid;grid-template-columns:1fr 1.5fr;gap:40px;align-items:center}.web>*{min-width:0}
.win{border:1px solid var(--line);border-radius:14px;overflow:hidden;background:var(--card);box-shadow:0 30px 60px rgba(0,0,0,.5)}
.win i{display:inline-block;width:10px;height:10px;border-radius:50%;background:#384053;margin:12px 0 10px 8px}
.win img{display:block;width:100%;height:auto}
details{background:var(--card);border:1px solid var(--line);border-radius:14px;margin-bottom:10px}
summary{cursor:pointer;padding:17px 20px;font-weight:700;list-style:none;display:flex;justify-content:space-between;gap:12px}
summary::after{content:"+";color:var(--acc);font-size:22px;line-height:1}details[open] summary::after{content:"−"}
details>div{padding:0 20px 18px;color:#c3cad6}details ol,details ul{margin:0 0 14px;padding-left:20px}
code{background:#1b202c;border-radius:5px;padding:1px 6px;font-size:.88em;overflow-wrap:anywhere}
.warn{border-left:3px solid #f0c13a;padding-left:12px}
footer{border-top:1px solid var(--line);padding:30px 0 46px;color:var(--mut);font-size:14px}
.sw{display:grid;grid-template-columns:1.4fr 1fr;gap:40px;align-items:start}.sw>*{min-width:0}
.sw ol{padding-left:22px;font-size:18px}.sw li{margin-bottom:12px}
.big-btn{font-size:18px;padding:16px 30px}.small{color:var(--mut);font-size:15px}
.tree{margin:0;background:var(--card);border:1px solid var(--line);border-radius:14px;padding:18px 20px}.tree figcaption{color:var(--mut);font-size:14px}
.tree pre{margin:12px 0 0;font:15px/1.9 ui-monospace,Menlo,Consolas,monospace;overflow-x:auto}.tree b{color:var(--acc)}
@media(max-width:820px){.hero,.web,.sw{grid-template-columns:1fr;gap:34px}.three{grid-template-columns:1fr;max-width:420px;margin:0 auto}.hero{padding-bottom:52px}section{padding:48px 0}}
"""

# Screens reachable with the arrow keys on the drawn Cardputer: rows are pages (left/right), columns go down.
PAGES = [["over", "over2", "load-graph", "mem-graph"], ["cpu", "cpu-graph"], ["gpu"], ["ram"], ["system", "system2", "system3"], ["sensors", "power", "sens-graph"], ["profile"]]

JS = """<script>(function(){var d=document.getElementById('demo');if(!d)return;var P=%s,p=0,l=0,i=d.querySelector('.big img'),s=d.querySelector('#lcd'),base=d.dataset.base,touched=false;
function show(){var u=base+P[p][l]+'.svg';i.src=u;s.setAttribute('href',u)}
function go(k){if(k==='l'){p=(p+P.length-1)%%P.length;l=0}else if(k==='r'){p=(p+1)%%P.length;l=0}else if(k==='u'){l=Math.max(0,l-1)}else{l=Math.min(P[p].length-1,l+1)}show()}
d.querySelectorAll('[data-k]').forEach(function(b){function press(e){e.preventDefault();touched=true;go(b.getAttribute('data-k'))}b.addEventListener('click',press);b.addEventListener('keydown',function(e){if(e.key==='Enter'||e.key===' ')press(e)})});
var all=[];P.forEach(function(r,a){r.forEach(function(_,b){all.push([a,b])})});all.forEach(function(x){new Image().src=base+P[x[0]][x[1]]+'.svg'});
var n=0;i.addEventListener('click',function(){touched=true;n=(n+1)%%all.length;p=all[n][0];l=all[n][1];show()});
if(!matchMedia('(prefers-reduced-motion: reduce)').matches)setInterval(function(){if(touched||document.hidden)return;n=(n+1)%%all.length;p=all[n][0];l=all[n][1];show()},2600)})()</script>"""

# Keyboard legends as printed on the device: (label, shifted label, coloured tag)
KEYROWS = [
    [("esc", "", "#f26a21"), ("1", "!", ""), ("2", "@", ""), ("3", "#", ""), ("4", "$", ""), ("5", "%", ""), ("6", "^", ""), ("7", "&", ""), ("8", "*", ""), ("9", "(", ""), ("0", ")", ""), ("_", "-", ""), ("=", "+", ""), ("del", "", "#17181c")],
    [("tab", "", "#d9dbde"), ("Q", "", ""), ("W", "", ""), ("E", "", ""), ("R", "", ""), ("T", "", ""), ("Y", "", ""), ("U", "", ""), ("I", "", ""), ("O", "", ""), ("P", "", ""), ("[", "{", ""), ("]", "}", ""), ("\\", "|", "")],
    [("fn", "", "#f26a21"), ("Aa", "", "#2f6fb2"), ("A", "", ""), ("S", "", ""), ("D", "", ""), ("F", "", ""), ("G", "", ""), ("H", "", ""), ("J", "", ""), ("K", "", ""), ("L", "", ""), (";", ":", ""), ("'", '"', ""), ("ok", "", "#17181c")],
    [("ctrl", "", "#d9dbde"), ("opt", "", "#19b58c"), ("alt", "", "#d9dbde"), ("Z", "", ""), ("X", "", ""), ("C", "", ""), ("V", "", ""), ("B", "", ""), ("N", "", ""), ("M", "", ""), (",", "<", ""), (".", ">", ""), ("/", "?", ""), ("\u2423", "", "")]]
ARROWS = {";": ("u", "M0-7 7 4H-7Z"), ",": ("l", "M-7 0 4-7V7Z"), ".": ("d", "M0 7 7-4H-7Z"), "/": ("r", "M7 0-4-7V7Z")}


def device(screen):
    """Inline SVG; the screen is a picture, the four arrow keys are buttons."""
    o = ['<svg class="adv" viewBox="0 0 860 560" role="group" aria-label="M5Stack Cardputer ADV">',
         '<defs><linearGradient id="body" x1="0" y1="0" x2="0" y2="1"><stop offset="0" stop-color="#f3f4f5"/><stop offset="1" stop-color="#d6d8db"/></linearGradient>'
         '<linearGradient id="metal" x1="0" y1="0" x2="0" y2="1"><stop offset="0" stop-color="#e9eaec"/><stop offset=".5" stop-color="#8d929a"/><stop offset="1" stop-color="#d0d3d7"/></linearGradient></defs>',
         '<rect x="10" y="22" width="832" height="530" rx="20" fill="#72767e"/>',
         '<rect x="10" y="8" width="832" height="530" rx="20" fill="url(#body)" stroke="#fff" stroke-opacity=".7" stroke-width="1.5"/>',
         # name card
         '<rect x="30" y="28" width="158" height="158" rx="10" fill="#fbfbfc"/>',
         '<path d="M38 52V36h16M164 36h16v16M38 162v16h16M164 178h16v-16" fill="none" stroke="#2a8fd6" stroke-width="5"/>',
         '<text x="109" y="64" class="t" font-size="20" letter-spacing="1">CARDPUTER</text><text x="109" y="112" class="t" font-size="52">ADV</text>',
         '<rect x="101" y="124" width="16" height="30" rx="8" fill="#f26a21"/><path d="M95 142c0 20 28 20 28 0M109 157v10" fill="none" stroke="#f26a21" stroke-width="4"/>',
         '<text x="66" y="208" class="t" font-size="20">II</text><circle cx="126" cy="201" r="11" fill="#c3c6cb" stroke="#8b9098" stroke-width="3"/>',
         # screen
         '<rect x="206" y="28" width="258" height="162" rx="14" fill="#08090b"/>',
         f'<image id="lcd" href="{screen}" x="221" y="45" width="228" height="128"/>',
         '<text x="529" y="80" class="t" font-size="50" fill="#a3a8b0">M5</text>',
         '<circle cx="178" cy="203" r="0"/><circle cx="536" cy="188" r="13" fill="#c9ccd1" stroke="#8b9098" stroke-width="3"/><path d="M529 188h14" stroke="#6d727a" stroke-width="3"/>',
         # Stamp S3A module
         '<rect x="590" y="22" width="232" height="188" rx="8" fill="#fdfdfd" stroke="#c4c7cc"/>',
         '<text transform="translate(624 116) rotate(-90)" class="t" font-size="28">STAMP<tspan fill="#d3302f">S3A</tspan></text>',
         '<text transform="translate(648 116) rotate(-90)" class="t" font-size="14" fill="#555b64">ESP32-S3FN8 · 2.4G</text>']
    for x, y, w, h, c in ((664, 40, 30, 44, "#f26a21"), (700, 40, 22, 66, "#19b58c"), (728, 40, 22, 30, "#2a8fd6"), (664, 92, 30, 22, "#17181c"), (728, 78, 22, 54, "#d3302f"),
                          (664, 122, 58, 14, "#e8b923"), (664, 144, 86, 10, "#8a4fc0"), (664, 162, 86, 10, "#c4c7cc")):
        o.append(f'<rect x="{x}" y="{y}" width="{w}" height="{h}" rx="3" fill="{c}"/>')
    for i in range(7):
        o.append(f'<circle cx="{668 + i * 14}" cy="192" r="4.5" fill="#d9a93a"/>')
    o.append('<rect x="780" y="70" width="70" height="92" rx="14" fill="url(#metal)" stroke="#767b83" stroke-width="2"/><rect x="826" y="84" width="14" height="64" rx="7" fill="#3a3e45"/>')
    # keyboard
    for r, row in enumerate(KEYROWS):
        for i, (label, shift, tag) in enumerate(row):
            x, y = 57 + i * 56.8, 250 + r * 76
            arrow = ARROWS.get(label)
            g = []
            if tag:
                ink = "#22242a" if tag == "#d9dbde" else "#fff"
                g.append(f'<rect x="{x - 21:.1f}" y="{y - 21}" width="42" height="27" rx="5" fill="{tag}"/><text x="{x:.1f}" y="{y - 1}" class="t" font-size="19" fill="{ink}">{label}</text>')
            elif arrow:
                g.append(f'<path transform="translate({x - 14:.1f} {y - 8})" d="{arrow[1]}" fill="#f26a21"/><text x="{x + 6:.1f}" y="{y}" class="t" font-size="19">{html.escape(label)}</text>'
                         f'<text x="{x + 21:.1f}" y="{y - 8}" class="t" font-size="13">{html.escape(shift)}</text>')
            elif shift:
                g.append(f'<text x="{x - 6:.1f}" y="{y}" class="t" font-size="21">{html.escape(label)}</text><text x="{x + 12:.1f}" y="{y - 8}" class="t" font-size="14">{html.escape(shift)}</text>')
            else:
                g.append(f'<text x="{x:.1f}" y="{y}" class="t" font-size="21">{html.escape(label)}</text>')
            g.append(f'<rect class="cap" x="{x - 19:.1f}" y="{y + 12}" width="38" height="27" rx="13" fill="#1b1d22"/><rect x="{x - 12:.1f}" y="{y + 15}" width="24" height="6" rx="3" fill="#fff" opacity=".13"/>')
            if arrow:
                o.append(f'<g class="btnkey" data-k="{arrow[0]}" role="button" tabindex="0" aria-label="{ {"u": "up", "d": "down", "l": "left", "r": "right"}[arrow[0]] }">'
                         f'<rect x="{x - 28:.1f}" y="{y - 26}" width="56" height="74" rx="8" fill="#f26a21" fill-opacity="0"/>' + "".join(g) + "</g>")
            else:
                o.append("".join(g))
    o.append("</svg>")
    return "".join(o)


def mini(shot, caption):
    return (f'<figure class="mini"><div class="lcd"><img src="{shot}" width="960" height="540" loading="lazy" alt="{caption}"></div>'
            f"<figcaption>{caption}</figcaption></figure>")


def fold(title, body):
    return f"<details><summary>{title}</summary><div>{body}</div></details>"


def ol(items):
    return "<ol>" + "".join(f"<li>{x}</li>" for x in items) + "</ol>"


def page(lang):
    t = T[lang]
    up = "" if lang == "en" else "../"
    url = BASE + ("" if lang == "en" else lang + "/")
    s = up + "shots/" + ("ru" if lang == "ru" else "en") + "-"
    web = up + "shots/web-" + ("ru" if lang == "ru" else "en") + ".png"
    alternates = "".join(f'<link rel="alternate" hreflang="{k}" href="{BASE}{"" if k == "en" else k + "/"}">\n' for k in LANGS)
    options = "".join(f'<option value="{k}"{" selected" if k == lang else ""}>{v}</option>' for k, v in LANGS.items())
    redirect = ("<script>(function(){try{var s=%s;var c=localStorage.getItem('lang');if(!c){var n=navigator.languages||[navigator.language];"
                "for(var i=0;i<n.length&&!c;i++){var p=(n[i]||'').slice(0,2).toLowerCase();if(s.indexOf(p)>=0)c=p;else if(p==='uk'||p==='be'||p==='kk')c='ru'}}"
                "if(c&&c!=='en'&&s.indexOf(c)>=0)location.replace(c+'/'+location.hash)}catch(e){}})()</script>\n" % json.dumps(list(LANGS))) if lang == "en" else ""
    ld = {"@context": "https://schema.org", "@type": "SoftwareApplication", "name": "NXCockpit", "description": t["desc"], "url": url, "inLanguage": lang,
          "applicationCategory": "UtilitiesApplication", "operatingSystem": "M5Stack Cardputer ADV, Nintendo Switch (Atmosphère)",
          "offers": {"@type": "Offer", "price": "0", "priceCurrency": "USD"}, "sameAs": REPO}
    setup = (
        fold(t["need"], "<ul>" + "".join(f"<li>{x}</li>" for x in t["need_list"]) + "</ul>")
        + f'<div id="cardputer"></div>' + fold("1 · " + t["cp"], ol(t["cp_steps"])
            + f'<div class="btns"><esp-web-install-button manifest="{up}firmware/manifest.json"><button class="btn" slot="activate">{t["cp_btn"]}</button>'
              f'<span slot="unsupported" class="warn">{t["cp_bad"]}</span><span slot="not-allowed" class="warn">{t["cp_bad"]}</span></esp-web-install-button>'
              f'<a class="btn alt" href="{up}firmware/nxcockpit-cardputer.bin" download>{t["cp_bin"]} · v{VERSION}</a></div>'
              f'<p><a href="{M5BURNER}">{t["cp_m5"]}</a> <code>{M5CODE}</code></p>'
              f'<p>{t["cp_pro"]} <code>esptool.py --chip esp32s3 write_flash 0x0 nxcockpit-cardputer.bin</code></p>')
        + fold("2 · " + t["con"], ol(t["con_steps"]) + f'<p><a href="{REPO}/tree/main/cardputer#keys">{t["allkeys"]}</a></p>')
        + fold(t["safe"], f'<p class="warn">{t["risk"]}</p><p>{t["tested"]}</p><p>{t["uv_tested"]}</p><p>{t["mem_tested"]}</p>')
        + fold(t["rm"], f'<p>{t["rm_text"]}</p>'))
    return f"""<!doctype html>
<html lang="{lang}">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>{t["title"]}</title>
<meta name="description" content="{t["desc"]}">
<meta name="keywords" content="{t["kw"]}">
<link rel="canonical" href="{url}">
{alternates}<link rel="alternate" hreflang="x-default" href="{BASE}">
<meta property="og:type" content="website">
<meta property="og:title" content="{t["title"]}">
<meta property="og:description" content="{t["desc"]}">
<meta property="og:url" content="{url}">
<meta property="og:image" content="{BASE}og.png">
<meta name="twitter:card" content="summary_large_image">
<meta name="theme-color" content="#07080c">
<meta name="color-scheme" content="dark">
<link rel="icon" href="{up}favicon.ico" sizes="48x48">
<link rel="icon" href="{up}favicon.svg" type="image/svg+xml">
<link rel="icon" href="{up}icons/icon-120.png" sizes="120x120" type="image/png">
<link rel="apple-touch-icon" href="{up}apple-touch-icon.png">
<link rel="manifest" href="{up}site.webmanifest">
<link rel="stylesheet" href="{up}style.css?v=5">
<script type="application/ld+json">{json.dumps(ld, ensure_ascii=False)}</script>
{redirect}</head>
<body>
<header><div class="w"><a class="logo" href="./">NXCOCKPIT</a><nav><a href="{REPO}">GitHub</a><select id="lang" aria-label="Language">{options}</select></nav></div></header>
<main class="w">
<div class="hero">
<div><h1>{t["h1"]}</h1><p class="lead">{t["lead"]}</p><div class="btns"><a class="btn" href="#switch">{t["hero_sw"]}</a><a class="btn alt" href="#cardputer">{t["hero_cp"]}</a><a class="btn alt" href="#web">{t["offline"]}</a></div></div>
<div id="demo" data-base="{s}">{device(s + "over.svg")}<div class="lcd big"><img src="{s}over.svg" width="960" height="540" alt="NXCockpit, Cardputer ADV"></div><p class="hint">{t["keys"]}</p></div>
</div>
<section id="switch"><h2>{t["sw"]}</h2><div class="sw"><div><p><a class="btn big-btn" href="{up}download/nxcockpit-switch.zip" download>{t["sw_get"]}</a></p>{ol(t["sw_steps"])}<p class="small">{t["sw_noreader"]}</p></div>
<figure class="tree"><figcaption>{t["sw_tree"]}</figcaption><pre>SD
└─ atmosphere
   └─ contents
      └─ <b>0100000000005357</b></pre></figure></div></section>
<section><h2>{t["graphs"]}</h2><div class="three">{mini(s + "load-graph.svg", t["g_load"])}{mini(s + "mem-graph.svg", t["g_temp"])}{mini(s + "sens-graph.svg", t["g_power"])}</div><p class="note">{t["g_note"]}</p></section>
<section><h2>{t["uv_h"]}</h2><p class="lead">{t["uv_p"]} {t["mem_p"]}</p><div class="three">{mini(s + "simple.svg", t["uv_a"])}{mini(s + "uv.svg", t["uv_b"])}{mini(s + "mem.svg", t["mem_a"])}</div><p class="note">{t["uv_note"]} {t["mem_note"]}</p></section>
<section id="web"><div class="web"><div><h2>{t["web"]}</h2><p class="lead">{t["web_text"]}</p><p><a class="btn" href="{up}offline/nxcockpit.html" download="nxcockpit.html">{t["web_get"]}</a></p><p class="lead">{t["web_how"]}</p></div>
<div class="win"><i></i><i></i><i></i><img src="{web}" width="1100" height="690" loading="lazy" alt="{t["offline"]}"></div></div></section>
<section id="setup"><h2>{t["setup"]}</h2>{setup}</section>
</main>
<footer><div class="w"><p class="thanks">{t["thanks"]} <a href="https://phonemaster.ge/" rel="noopener">Phone Master · phonemaster.ge</a></p><p><a href="{REPO}">GitHub</a> · GPL-2.0 · {t["legal"]}</p></div></footer>
<script>document.getElementById('lang').onchange=function(){{var c=this.value;try{{localStorage.setItem('lang',c)}}catch(e){{}}location.href='{up}'+(c==='en'?'':c+'/')||'./'}};
function openHash(){{var a=location.hash.slice(1),m=a&&document.getElementById(a);if(m&&m.nextElementSibling&&m.nextElementSibling.tagName==='DETAILS')m.nextElementSibling.open=true}}addEventListener('hashchange',openHash);openHash()</script>
{JS % json.dumps(PAGES)}
<script type="module" src="{up}vendor/esp-web-tools/install-button.js"></script>
</body>
</html>
"""


assert all(set(T[k]) == set(T["en"]) for k in LANGS), "a language is missing a text"
os.makedirs(os.path.join(DOCS, "offline"), exist_ok=True)
shutil.copy(os.path.join(ROOT, "web", "index.html"), os.path.join(DOCS, "offline", "nxcockpit.html"))
for sub in ("firmware", "download"):
    os.makedirs(os.path.join(DOCS, sub), exist_ok=True)
shutil.copy(FIRMWARE, os.path.join(DOCS, "firmware", "nxcockpit-cardputer.bin"))
with open(os.path.join(DOCS, "firmware", "manifest.json"), "w") as f:
    json.dump({"name": "NXCockpit", "version": VERSION, "new_install_prompt_erase": True,
               "builds": [{"chipFamily": "ESP32-S3", "parts": [{"path": "nxcockpit-cardputer.bin", "offset": 0}]}]}, f, indent=1)
    f.write("\n")
with zipfile.ZipFile(os.path.join(DOCS, "download", "nxcockpit-switch.zip"), "w") as z:
    for src, name in (("switch/release/exefs.nsp", "exefs.nsp"), ("switch/toolbox.json", "toolbox.json"), (None, "flags/boot2.flag")):
        info = zipfile.ZipInfo("atmosphere/contents/0100000000005357/" + name, (2026, 1, 1, 0, 0, 0))
        info.compress_type, info.external_attr = zipfile.ZIP_DEFLATED, 0o644 << 16
        data = b""  # flags/boot2.flag is empty: Atmosphère starts swmon at boot
        if src:
            with open(os.path.join(ROOT, src), "rb") as f:
                data = f.read()
        z.writestr(info, data)
with open(os.path.join(DOCS, "site.webmanifest"), "w") as f:  # PNG files come from site/icons.js
    json.dump({"name": "NXCockpit", "short_name": "NXCockpit", "start_url": "./", "display": "browser",
               "background_color": "#07080c", "theme_color": "#07080c",
               "icons": [{"src": f"icons/icon-{n}.png", "sizes": f"{n}x{n}", "type": "image/png"} for n in (48, 96, 192, 512)]
                        + [{"src": "icons/maskable-512.png", "sizes": "512x512", "type": "image/png", "purpose": "maskable"}]}, f, indent=1)
    f.write("\n")
with open(os.path.join(DOCS, "style.css"), "w") as f:
    f.write(CSS)
for lang in LANGS:
    d = DOCS if lang == "en" else os.path.join(DOCS, lang)
    os.makedirs(d, exist_ok=True)
    with open(os.path.join(d, "index.html"), "w") as f:
        f.write(page(lang))
print("built", len(LANGS), "pages")
