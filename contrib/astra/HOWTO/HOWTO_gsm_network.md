# Собственная GSM-сеть на osmocom: практическое HOWTO

Заметки Андрея о домашней GSM-сети на базе osmocom:
BTS на SDR, osmo-msc, osmo-hlr, внешние USSD-сервисы (EUSE), SMS-рассылки.
Задокументировано по мере работ, чтобы ничего не терялось и можно было
воспроизвести с нуля.

Архитектура сети:

```
Телефон (MS)
   |  радиоканал (GSM 900/1800)
BTS (SDR: osmo-trx / osmo-trx-pluto)
   |  Abis (IPA/E1 over TCP)
osmo-bts + osmo-bsc
   |  A (BSSAP over SCTP/localhost)
osmo-msc  <---->  osmo-hlr (GSUP, порт 4222)
   |                  |
   |                  +-- osmo-euse-demo (внешние USSD-сервисы)
   |
   +-- MNCC socket --> osmo-sip-connector --> Asterisk (план)
```

## Глава 1. USSD-сервисы через внешний EUSE

### 1.1. Что это и зачем

Стоковый `osmo-euse-demo` — это демо-эхо: на любой USSD-запрос он отвечает
`You sent "*103#"`. Мы превратили его в полноценный сервисный шлюз:

- `*102#` — реальная погода (curl к wttr.in);
- `*103#` — случайная цитата (shell-скрипт);
- `*100#` — приветствие сети;
- неизвестные коды — эхо (старое поведение сохранено как fallback).

Ключевой принцип: **логика сервисов живёт в конфиге, а не в коде**.
Любая правка ответа — это одна строка в текстовом файле, без перекомпиляции.
Демон перечитывает конфиг при каждом запросе, поэтому даже перезапускать
его не нужно.

### 1.2. Архитектура

```
Телефон --USSD--> MSC --GSUP(4222)--> HLR --GSUP--> osmo-euse-demo
                                                        |
                                                  /etc/euse/rules.conf
                                                        |
                                            exec: curl / shell-скрипты
```

HLR маршрутизирует USSD на внешнюю сущность (EUSE). Демон подключается
к GSUP-серверу HLR как клиент и обрабатывает запросы `PROC_SS_REQUEST`.

### 1.3. Запуск

```
~/osmo-hlr/src/osmo-euse-demo 127.0.0.1 4222
```

ВАЖНО: запускать по полному пути. Если запускать как `osmo-euse-demo`,
можно поймать старый бинарник из стоковой сборки — с symptoms: в логе
тот же ответ, но строки кода не совпадают. Первый признак «не тот бинарник» —
эхо вместо сервиса.

### 1.4. Конфиг правил: /etc/euse/rules.conf

Формат:

```
# <USSD-код>  text <готовый ответ>
# <USSD-код>  exec <shell-команда, stdout уходит в телефон>
# <USSD-код>  — точный код; * — любой код (fallback, по умолчанию эхо)
```

Рабочий пример:

```
*102# exec curl -s -m 5 'wttr.in/Bryansk?format=%C+%7C+%t+%7C+wind+%w+%7C+hum+%h'
*103# exec /root/VOICE/quote.sh
*100# text Welcome to my own GSM network!
```

Правила:
- строка читается слева направо: код, `text`/`exec`, аргумент;
- строки с `#` и пустые игнорируются;
- точное совпадение кода приоритетнее `*` (первое совпадение в файле);
- ответ вычищается от не-GSM-символов (sanitize_gsm7): всё, что не входит
  в 7-битный GSM-алфавит, заменяется пробелом. Кириллица пока не работает —
  нужен UCS-2 (см. «Следующие шаги»).

### 1.5. Скрипт цитат: /root/VOICE/quote.sh

```bash
#!/bin/sh
QUOTES="Imagination is more important than knowledge. - A.Einstein|I have not failed. I have just found 10000 ways that won't work. - T.Edison|The important thing is not to stop questioning. - A.Einstein|Any sufficiently advanced technology is indistinguishable from magic. - A.C.Clarke|Somewhere, something incredible is waiting to be known. - C.Sagan|The best way to predict the future is to invent it. - A.Kay|Per aspera ad astra. - Seneca"
N=$(echo "$QUOTES" | tr '|' '\n' | wc -l)
I=$(( $(date +%s) % N ))
echo "$QUOTES" | tr '|' '\n' | sed -n "$((I+1))p"
```

```
chmod +x /root/VOICE/quote.sh
```

Цитаты хранятся через `|`, выбор по времени суток — псевдослучайно и
работает в чистом POSIX sh. Добавление цитаты — правка одной строки.

### 1.6. Патч osmo-euse-demo.c — движок правил

Файл: `~/osmo-hlr/src/osmo-euse-demo.c`. Полная рабочая версия лежит в
репозитории (этот README — сценарий по памяти, точный код смотрите в git).

Две функции:

- `run_cmd(cmd, buf, len)` — выполняет shell-команду через `popen()`,
  забирает первую строку stdout, чистит от не-GSM символов;
- `route_ussd(code, buf, len)` — читает rules.conf, ищет совпадение по коду
  (или `*`), заполняет `buf` ответом; возвращает 0, если совпадений нет.

Точка вызова — в `euse_rx_proc_ss_req`, вместо старого блока с `strcmp`
по кодам:

```c
if (!route_ussd((const char *)req.ussd_text, buf, sizeof(buf)))
        snprintf(buf, sizeof(buf), "You sent \"%s\"", req.ussd_text);
return euse_tx_ussd_resp_7bit(gsupc, gsup->imsi, gsup->session_id, true, req.invoke_id, buf);
```

Каст `(const char *)req.ussd_text` нужен: поле `ussd_text` объявлено как
`uint8_t *`, и без него gcc даёт warning про signedness (безвредный, но
чистоту сборки лучше держать).

### 1.7. Сборка

```
cd ~/osmo-hlr && make -j4
```

Перезапуск демона: `Ctrl+C` старому, запуск нового по полному пути.
Конфиг перечитывается на каждый запрос — перезапускать при правке
rules.conf НЕ нужно.

### 1.8. Проверка

На трубке: `*102#`, `*103#`, `*100#`.

Ожидаемый лог демона:

```
osmo-euse-demo.c:193 Rx .../0x2000000c: USSD SessionState=BEGIN, OpCode=ProcessUssReq, '*102#'
osmo-euse-demo.c:174 Tx .../0x2000000c: USSD Result(28, END, 'Light freezing rain | +1  C | wind    13km/h | hum 96%')
```

### 1.9. Грабли, на которые уже наступили

| Симптом | Причина | Лечение |
|---|---|---|
| Ответ «You sent ...» вместо сервиса после правок | Запущен старый бинарник из PATH | Запускать `~/osmo-hlr/src/osmo-euse-demo` по полному пути |
| `Syntax error: "(" unexpected` в логе, `Error: no output` | popen запускает /bin/sh = dash, dash не знает bash-массивов и $RANDOM | Писать скрипты в POSIX sh, либо шебанг `#!/bin/bash` |
| Warning: pointer targets differ in signedness | `req.ussd_text` — uint8_t* | Каст к `(const char *)` |

### 1.10. Следующие шаги по USSD

- **UCS-2 (кириллица).** 7-битный GSM-алфавит русских букв не содержит.
  Нужна функция сборки facility IE в UCS-2 (взамен
  `gsm0480_gen_ussd_resp_7bit`), тогда в rules.conf можно писать по-русски.
- **Меню-сессия.** Один код с пунктами 1/2/3 — потребуется обработка
  CONTINUE вместо только BEGIN (сейчас демо отвергает не-BEGIN сессии).
- **Кэш погоды.** Раз в 10 минут в файл, curl из кэша — чтобы сеть не ждала
  внешний запрос.
- **systemd-сервис** для демона с автозапуском.

## Глава 2. SMS-рассылка погоды через VTY osmo-msc

### 2.1. Как это работает

Через cron запускается скрипт, который:

1. проверяет, что `osmo-msc` запущен (чтобы не спамить ошибками);
2. получает погоду от скрипта `/usr/local/bin/ussd_weather.sh`
   (тот же источник, что питает USSD `*102#`);
3. вырезает эмодзи и лишние пробелы — SMS с не-GSM-символами уйдут в
   UCS-2, что уменьшит длину сообщения с 160 до 70 символов;
4. подключается к VTY osmo-msc (127.0.0.1:4254) и посылает команды
   рассылки через netcat.

Ключевая команда VTY (вручную можно проверить через `telnet 127.0.0.1 4254`):

```
enable
subscriber extension <номер-получателя> sms sender extension <номер-отправителя> send <текст>
```

### 2.2. Скрипт: /root/VOICE/sms/weatherSMS.sh

```bash
#!/bin/bash

# Абсолютные пути для cron
PERL=/usr/bin/perl
TR=/usr/bin/tr
NC=/usr/bin/nc
MSC_VTY_IP="127.0.0.1"
MSC_VTY_PORT="4254"

# 0. Проверяем, запущен ли osmo-msc, чтобы не спамить логами ошибками
if ! pgrep -x "osmo-msc" > /dev/null; then
    echo "[-] OsmoMSC не запущен. Пропускаем рассылку."
    exit 1
fi

# 1. Запускаем скрипт погоды и сохраняем вывод
RAW_WEATHER=$(/usr/local/bin/ussd_weather.sh)

# 2. Вырезаем тяжелые графические эмодзи, оставляем текст, цифры, градусы и стрелочки
WEATHER=$(echo "$RAW_WEATHER" | $PERL -pe 's/[\x{1F300}-\x{1F6FF}\x{2600}-\x{26FF}]//g' | $TR -s ' ')

# Если скрипт вернул пустоту, делаем жесткий стоп
if [ -z "$WEATHER" ]; then
    echo "[-] Скрипт погоды вернул пустую строку. Выход."
    exit 1
fi

# 3. Список номеров, кому шлем СМС
TARGET_NUMBERS=("EXT1" "EXT2" "EXT3")

# 4. Номер существующего абонента-отправителя
SENDER="SENDER_EXT"

echo "========================================="
echo "[$(date '+%Y-%m-%d %H:%M:%S')] Запуск рассылки погоды"
echo "[*] Текст к отправке: $WEATHER"

# 5. Передаем команду в консоль MSC
(
echo "enable"
for num in "${TARGET_NUMBERS[@]}"; do
    echo "subscriber extension $num sms sender extension $SENDER send $WEATHER"
done
echo "exit"
) | $NC -w 3 $MSC_VTY_IP $MSC_VTY_PORT

if [ $? -eq 0 ]; then
    echo "[+] Рассылка успешно выполнена."
else
    echo "[-] Ошибка при подключении к OsmoMSC VTY."
fi
echo "========================================="
```

### 2.3. Настройка cron

```
chmod +x /root/VOICE/sms/weatherSMS.sh
crontab -e
```

Пример строки (каждый час с 8 до 22):

```
0 8-22 * * * /root/VOICE/sms/weatherSMS.sh >> /var/log/sms_weather.log 2>&1
```

Примечание: в cron важно использовать абсолютные пути для всех команд
(в скрипте так и сделано) — PATH у cron минимальный.

### 2.4. Нюансы и возможные грабли

- **Отправитель** (`SENDER="SENDER_EXT"`) должен быть реальным абонентом в HLR,
  иначе MSC может не принять команду.
- **Длина SMS:** GSM-7 — до 160 символов, UCS-2 (есть не-GSM символы) — 70.
  Скрипт вырезает эмодзи, но стрелочки/градусы стоит перепроверить: если
  в тексте остались только символы GSM-алфавита, длина полная.
- **Тишина в ночи:** рассылка по крону ходит и ночью, если трубка в сети —
  абонент получит SMS среди сна. Диапазон часов в cron решает это.
- **Одновременный запуск:** если cron запустит скрипт дважды (например,
  при долгом ответе VTY), команды могут задублироваться. При желании
  добавить flock: `flock -n /tmp/sms_weather.lock` перед основным блоком.
- **Ошибки VTY не видны:** nc просто открывает сессию и уходит; если MSC
  отвергнет команду (опечатка в extension), скрипт все равно вернет OK.
  Для строгой проверки стоит парсить ответ VTY (добавить expect-логику
  или libosmocore-скрипт).

### 2.5. Проверка

1. Запустить скрипт руками: `/root/VOICE/sms/weatherSMS.sh`.
2. Убедиться, что в выводе `[+] Рассылка успешно выполнена.`
3. Проверить трубку — SMS с погодой должна прийти.
4. В логе osmo-msc должны быть строки про SMS submission от отправителя 171.

## Глава 3. Переход на osmo-trx-pluto (критически важный пункт)

**Цель:** заменить osmo-trx с SoapySDR на нативный osmo-trx-pluto
(форк Manawyrm под ADALM-Pluto). Разгрузка CPU и прямая работа с Pluto
без слоя Soapy.

### 3.1. Что известно

- osmo-trx-pluto от Manawyrm работает с ADALM-Pluto напрямую (libad9361/libiio),
  SoapySDR в цепочке не нужен.
- Ожидается существенная разгрузка CPU на atom-машине.

### 3.2. Как это сделано (рабочая схема)

Итого решено: osmo-trx НЕ собираем сами — берём готовую прошивку.

Источники:
- проект: PlutoSDR 2G/GSM Transceiver (osmo-trx-pluto, libiio/libad9361,
  без SoapySDR)
- прошивка (ramdisk с osmo-trx-pluto внутри):
  https://github.com/Manawyrm/osmo-trx-pluto-fw
- исходники osmo-trx-pluto: https://github.com/Manawyrm/osmo-trx-pluto
- buildroot для прошивки: https://github.com/Manawyrm/osmo-trx-pluto-buildroot
- рабочий ramdisk (проверенный вариант, от Алексея @OborotBolta) —
  в нашем репозитории: contrib/astra/pluto/uramdisk.image.gz
  (там же SD-набор PlutoSkyManawyrm в contrib/astra/pluto/SD_Pluto_Sky/
  и файлы для jffs2 в contrib/astra/pluto/jffs2/)

В ramdisk уже собраны osmo-trx-pluto и все нужные библиотеки,
IP Плуто (192.168.1.10) назначается автоматически.

Важно от автора fw: это сильно модифицированный форк osmo-trx, EDGE и
декодер Витерби не работают — в конфиге обязательны `egprs disable` и
`viterbi-eq disable`. Тайминги в порядке — проверено на трёх Плуто.

Подходит для плат с SD-слотом: Pluto+ ("Плуто Плюс"), PlutoSky, LibreSDR.

#### Загрузка и авторан

Загрузчик Zynq однозначен: выбран источник SD — ищет загрузку только там,
QSPI не участвует. С SD берутся ровно три файла: devicetree.dtb, uImage,
uramdisk.image.gz (FAT32, /dev/mmcblk0p1).

Рамдиск неизменяемый (он и не нужен): всё хозяйство живёт в /mnt/jffs2 —
это раздел QSPI-флешки Плуто, смонтированный как каталог. Переживает
перезагрузку и правится через WinSCP/MobaXterm.

#### Установка

1. SD-карту в кардридер, на ПК с Windows (или Linux) заменить
   uramdisk.image.gz на файл из прошивки Манавирма. Стоковый сохранить
   в папке Stock (на проверенной SD он там и лежит).
2. Загрузить Плуто с SD, зайти по SSH и через WinSCP/MobaXterm залить
   в /mnt/jffs2: autorun.sh, GSM.ftr, gsmfir.sh, etc/osmo-trx-pluto.cfg.
3. ОБЯЗАТЕЛЬНО: chmod +x /mnt/jffs2/autorun.sh — без права на запуск
   авторан молча не сработает (типичная грабля).
4. В etc/osmo-trx-pluto.cfg: bind-ip оставить 192.168.1.10 (его
   раздаёт рамдиск), remote-ip изменить на IP вашего хоста с osmo-bts.

autorun.sh (выполняется после подъёма рутфса):

```sh
#!/bin/sh
/opt/osmo-trx-pluto.sh
```

/opt/osmo-trx-pluto.sh — watchdog-цикл (Buildroot без systemd, поэтому
while true + sleep 5):

```sh
#!/bin/sh
while true
do
        /usr/bin/osmo-trx-pluto -C /mnt/jffs2/etc/osmo-trx-pluto.cfg
        sleep 5
done
```

#### Конфиг /mnt/jffs2/etc/osmo-trx-pluto.cfg (рабочий, с пояснениями)

```text
log stderr
 logging filter all 1
 logging color 1
 logging print category 1
 logging timestamp 0
 logging print file basename last
 logging print level 1
 logging level set-all notice
line vty
 no login
cpu-sched
 policy rr 18
trx
 bind-ip 192.168.1.10      ! IP Плуто, раздаётся рамдиском автоматически
 remote-ip 192.168.1.55     ! ИЗМЕНИТЕ НА ВАШ: IP хоста с osmo-bts-trx
 tx-sps 4                   ! 4sps — штатный режим этого форка
 rx-sps 4
 egprs disable              ! обязательно, см. предупреждение автора fw
 viterbi-eq disable         ! обязательно, см. предупреждение автора fw
 chan 0                     ! одна несущая (ARFCN)
stats interval 10
stats reporter statsd
  remote-ip 127.0.0.1
  remote-port 9125
  level global
  no prefix
  enable
```

#### Изменения на хосте: два файла при переходе на прошивку

Трансивер теперь живёт на Плуто — хост запускает только osmo-bts-trx.
Нужны две правки, обе до первого запуска:

1. Скрипт запуска (tmux): закомментировать строку запуска
   osmo-trx-soapy — трансивер на хосте больше не нужен:

```bash
# tmux send-keys -t \$SESSION:0.1 'DIR=.../Transceiver52M' Enter
# tmux send-keys -t $SESSION:0.1 '$DIR/osmo-trx-soapy -C $DIR/test1.cfg' Enter
```

(строка osmo-bts-trx остаётся активной).

2. osmo-bts-trx.cfg: перенаправить TRX-адресацию на Плуто. Рабочий
   конфиг (значения 192.168.1.55/.10 — ИЗМЕНИТЕ НА ВАШИ):

```text
!
! OsmoBTS () configuration saved from vty
!!
!
log stderr
 logging color 1
 logging print category-hex 0
 logging print category 1
 logging timestamp 1
 logging print file basename last
 logging print level 1
 logging level rsl notice
 logging level oml notice
 logging level rll notice
 logging level rr notice
 logging level meas notice
 logging level pag error
 logging level l1c error
 logging level l1p error
 logging level dsp error
 logging level abis error
 logging level pcu error
!
line vty
 no login
!
phy 0
 osmotrx ip local 192.168.1.55    ! ИЗМЕНИТЕ НА ВАШ: IP хоста
 osmotrx ip remote 192.168.1.10   ! IP Плуто с osmo-trx-pluto
 instance 0
  osmotrx tx-attenuation 1
bts 0
 band GSM900
 ipa unit-id 901 0
 oml remote-ip 127.0.0.1
 gsmtap-sapi ccch
 gsmtap-sapi pdtch
 trx 0
  phy 0 instance 0
```

ВАЖНО: менять нужно ОБА адреса. Грабля №3: remote заменили, а local
оставили 127.0.0.1 — тогда osmo-bts-trx привяжет приёмные сокеты
к loopback, и UDP-поток бёрстов с Плуто (он шлёт на remote-ip своего
конфига, то есть на IP хоста) до BTS не дойдёт. Сеть «есть», но эхо
и registration молчат. local на хосте должен совпадать с remote-ip
в конфиге osmo-trx-pluto.cfg.

#### Эксплуатация и замеры

- Аптайм 10 суток непрерывно без падений (htop, 2026-12-25); работает
  в такой конфигурации около полугода.
- CPU: суммарно ~72% (потоки trx: ~100%, 39%, 34%, 17%, 10%),
  память 22.7 МБ из 100 МБ — запас есть.
- Частота опорника: на современных Плуто стоит TCXO и частоту он держит
  неплохо; начальная неточность гасится однократно через xo_correction
  в u-boot env (после прогрева 30+ минут).

### 3.3. Что осталось по osmo-trx-pluto

- [ ] Сравнить CPU/качество эха с osmo-trx-soapy на той же машине (atom).
- [ ] Опробовать второй канал (chan 1) — двухчастотный конфиг.
- [x] Вариант для PlutoSDR Nano — см. 3.4 (проверен в обоих вариантах;
      сам Nano уже передан, раздел — рабочая заготовка).

### 3.4. Вариант для PlutoSDR Nano (без SD-слота)

У Nano нет SD-слота: загрузка только из QSPI. Пересобирать прошивку
не нужно — рутфс не трогаем вовсе. Всё хозяйство кладём в /mnt/jffs2,
а при каждой загрузке стоковый init выполняет наш правленый
/mnt/jffs2/autorun.sh.

Файлы лежат в репозитории (contrib/astra/pluto/nano/):

- autorun.sh            — вариант 1: работа по USB (RNDIS);
- osmo-libs.tar.gz      — библиотеки для запуска osmo-trx-pluto;
- osmo-trx-pluto.zip    — бинарник (~120 КБ);
- osmo-trx-pluto.cfg    — конфиг (IP подставляется на лету);
- Eth0/                 — полный набор для ethernet-режима
                          (свой autorun.sh, libs, zip, cfg).

Логика авторана:

1. Библиотеки из архива распаковываются в /usr/lib. Рутфс живёт
   в RAM, поэтому при перезагрузке libs исчезают — и честно
   распаковываются заново при следующем старте. Во флешку ничего
   не пишем.
2. Бинарник распаковывается из zip в /tmp (unzip -p; если не вышел —
   unzip -o), chmod +x.
3. Выбор варианта РУЧНОЙ, автопереключения нет: вытаскивание
   ethernet-свистка из USB режим само не переключает (проверено).
   Работаем по USB (RNDIS) — вариант 1; работаем по ethernet —
   вариант 2 (Eth0/autorun.sh).
4. Старт с логом в /tmp/autorun.log (tmpfs — QSPI не изнашивается):
   там режим, rc распаковки libs, pid и вывод ps.

ВАЖНО: материал проверен на живом Nano в обоих вариантах; после
проверки сам Nano передан дальше — раздел остаётся как рабочая
заготовка для владельцев Nano.

Вариант 1 — USB/RNDIS (contrib/astra/pluto/nano/autorun.sh):

```sh
#!/bin/sh
LOG=/tmp/autorun.log
{
echo "=== autorun start ==="
killall osmo-trx-pluto 2>/dev/null

tar -xaf /mnt/jffs2/osmo-libs.tar.gz -C /usr/lib 2>/dev/null || \
  gunzip -c /mnt/jffs2/osmo-libs.tar.gz | tar -xf - -C /usr/lib
echo "libs rc=\$?"

unzip -p /mnt/jffs2/osmo-trx-pluto.zip > /tmp/osmo-trx-pluto 2>/dev/null
[ -s /tmp/osmo-trx-pluto ] || unzip -o /mnt/jffs2/osmo-trx-pluto.zip -d /tmp/
chmod +x /tmp/osmo-trx-pluto

/tmp/osmo-trx-pluto -C /mnt/jffs2/osmo-trx-pluto.cfg &
echo "pid=$!"

sleep 3
ps | grep osmo-trx | grep -v grep
} > $LOG 2>&1
```

Вариант 2 — ethernet (contrib/astra/pluto/nano/Eth0/autorun.sh,
проверен в ethernet-режиме; переключатель USB-ролей внутри — рабочая
заготовка, при неиспользуемом RNDIS не мешает):

```sh
#!/bin/sh
LOG=/tmp/autorun.log
{
echo "=== autorun start ==="
killall osmo-trx-pluto 2>/dev/null

# --- 0. выбор режима: host (свисток) или gadget (RNDIS) ---
mount -t debugfs none /sys/kernel/debug 2>/dev/null
echo host > /sys/kernel/debug/usb/ci_hdrc.0/role
i=0; while [ $i -lt 10 ]; do [ -e /sys/class/net/eth0 ] && break; sleep 1; i=$((i+1)); done

if [ -e /sys/class/net/eth0 ]; then
  ifconfig eth0 192.168.1.200 netmask 255.255.255.0 up
  BIND=192.168.1.200;  REMOTE=192.168.1.55     # ИЗМЕНИТЕ НА ВАШ: IP хоста
  MODE=ethernet
else
  echo gadget > /sys/kernel/debug/usb/ci_hdrc.0/role
  BIND=192.168.2.1;    REMOTE=192.168.2.10     # RNDIS
  MODE=rndis
fi
echo "mode=$MODE"

# --- 1. библиотеки ---
tar -xaf /mnt/jffs2/osmo-libs.tar.gz -C /usr/lib 2>/dev/null || \
  gunzip -c /mnt/jffs2/osmo-libs.tar.gz | tar -xf - -C /usr/lib
echo "libs rc=$?"

# --- 2. бинарник ---
unzip -p /mnt/jffs2/osmo-trx-pluto.zip > /tmp/osmo-trx-pluto 2>/dev/null
[ -s /tmp/osmo-trx-pluto ] || unzip -o /mnt/jffs2/osmo-trx-pluto.zip -d /tmp/
chmod +x /tmp/osmo-trx-pluto

# --- 3. конфиг-копия с IP под режим ---
sed -e "s/^ bind-ip .*/ bind-ip $BIND/" \
    -e "s/^ remote-ip .*/ remote-ip $REMOTE/" \
    /mnt/jffs2/osmo-trx-pluto.cfg > /tmp/osmo-trx-pluto.cfg
grep -E "bind-ip|remote-ip" /tmp/osmo-trx-pluto.cfg

# --- 4. старт ---
/tmp/osmo-trx-pluto -C /tmp/osmo-trx-pluto.cfg &
echo "pid=$!"

sleep 3
ps | grep osmo-trx | grep -v grep
} > $LOG 2>&1
```

ОТЛИЧИЯ от схемы 3.2 (PlutoSky): конфиг не в /mnt/jffs2/etc/, а рядом;
бинарник не в прошивке, а в zip; watchdog-цикла нет — запуск
однократный (в 3.2 — while true + sleep 5).

Диагностика: cat /tmp/autorun.log — там режим, rc распаковки libs,
pid и вывод ps. Если процесса нет — смотреть лог, а не гадать.
