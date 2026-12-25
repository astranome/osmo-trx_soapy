# USSD-сервисы в собственной GSM-сети: пошаговый HOWTO

> **Примечание об окружении.** Все пути в этом документе — из моей практики. На моей машине
> ("atom", раньше RPi4) конфиги и скрипты всей базовой станции лежат в `/root/VOICE`:
> там же `quote.sh`, `ussd_weather.sh` и файлы `osmo-hlr.cfg`, `osmo-msc.cfg` и т.д.
> У вас этот путь будет другим — подставляйте свой везде, где видите `/root/VOICE`.

> Часть цикла «Собственная GSM-сеть на osmocom». Этот документ — самодостаточная
> инструкция по пункту 1: внешние USSD-сервисы через EUSE. Предполагается, что
> osmo-bts/bsc/msc/hlr уже работают и телефон регистрируется в сети.
>
> Сеть: BTS на SDR (osmo-trx), osmo-msc, osmo-hlr (GSUP на 127.0.0.1:4222).
> Хост — atom-машина, ОС — Debian/Ubuntu.

## Что получится в итоге

| Код  | Сервис                                        |
|------|-----------------------------------------------|
| *100# | приветствие сети (текст из конфига)          |
| *102# | реальная погода (curl к wttr.in)             |
| *103# | случайная цитата (shell-скрипт)              |
| любой другой | эхо «You sent ...» (fallback демо)    |

Ключевой принцип: **логика сервисов живёт в конфиге, а не в коде**. Любая правка
ответа — одна строка в текстовом файле, без перекомпиляции. Демон перечитывает
конфиг на каждый запрос — перезапускать его не нужно.

## Карта файлов

| Файл | Действие | Что это |
|------|----------|---------|
| `~/osmo-hlr/src/osmo-euse-demo.c` | **изменить** (патч) | демо-эхо превращаем в движок правил |
| `/etc/euse/rules.conf` | **создать** | таблица «код → ответ/команда» |
| `/root/VOICE/quote.sh` | **создать** | генератор цитат для `*103#` |
| `osmo-hlr.cfg` | **изменить через VTY** | маршруты USSD в HLR |

Компилировать нужно только одно: `osmo-euse-demo` внутри дерева `osmo-hlr`.

---

## Шаг 1. Исходники и зависимости

Демон живёт в исходниках osmo-hlr: `~/osmo-hlr/src/osmo-euse-demo.c`.
Если дерево osmo-hlr ещё не собрано с нуля:

```bash
sudo apt install build-essential git autoconf automake libtool pkg-config libtalloc-dev libosmocore-dev
git clone git://git.osmocom.org/osmo-hlr ~/osmo-hlr
cd ~/osmo-hlr
autoreconf -fi
./configure
make -j4
```

Проверить, что бинарник на месте:

```bash
ls -la ~/osmo-hlr/src/osmo-euse-demo
```

> Если osmocom-пакеты уже ставились из исходников ранее (как у нас), просто
> убедитесь, что в дереве есть `src/osmo-euse-demo.c`.

## Шаг 2. Патч osmo-euse-demo.c

Открыть `~/osmo-hlr/src/osmo-euse-demo.c` и добавить две функции (перед
обработчиком запросов):

```c
/* Выполнить shell-команду, вернуть первую строку stdout,
   вычищенную от не-GSM-символов. */
static int run_cmd(const char *cmd, char *buf, size_t len)
{
        FILE *fp = popen(cmd, "r");
        if (!fp)
                return -1;
        if (!fgets(buf, len, fp)) {
                pclose(fp);
                return -1;   /* пустой вывод -> Error: no output */
        }
        pclose(fp);
        buf[strcspn(buf, "\r\n")] = '\0';
        sanitize_gsm7(buf);   /* убрать всё, что не входит в GSM-7 */
        return 0;
}

/* Прочитать /etc/euse/rules.conf и найти правило для кода.
   Возвращает 0, если совпадений нет (тогда вызовник даст эхо). */
static int route_ussd(const char *code, char *buf, size_t len)
{
        FILE *fp = fopen("/etc/euse/rules.conf", "r");
        char line[512];
        if (!fp)
                return -1;
        while (fgets(line, sizeof(line), fp)) {
                char *p = line;
                /* пропустить комментарии и пустые строки */
                while (*p == ' ' || *p == '\t') p++;
                if (*p == '#' || *p == '\n' || *p == '\0')
                        continue;
                /* формат: <код> text <ответ>   |   <код> exec <команда> */
                ...
        }
        fclose(fp);
        return -1;
}
```

Точную рабочую версию обеих функций смотрите в репозитории (git) — здесь
дан каркас по памяти. Суть парсинга простая: строка читается слева направо,
первый токен — код USSD (`*` = любой код), второй — `text` или `exec`,
дальше до конца строки — аргумент. Точное совпадение кода приоритетнее `*`.

**Точка вызова** — в `euse_rx_proc_ss_req`, вместо старого блока со
`strcmp` по кодам:

```c
if (!route_ussd((const char *)req.ussd_text, buf, sizeof(buf)))
        snprintf(buf, sizeof(buf), "You sent \"%s\"", req.ussd_text);
return euse_tx_ussd_resp_7bit(gsupc, gsup->imsi, gsup->session_id,
                              true, req.invoke_id, buf);
```

Каст `(const char *)req.ussd_text` обязателен: поле объявлено как
`uint8_t *`, и без каста gcc даёт warning про signedness (безвредный, но
чистоту сборки лучше держать).

## Шаг 3. Пересборка

```bash
cd ~/osmo-hlr && make -j4
```

## Шаг 4. Создать /etc/euse/rules.conf

```bash
sudo mkdir -p /etc/euse
sudo nano /etc/euse/rules.conf
```

Содержимое:

```
# <USSD-код>  text <готовый ответ>
# <USSD-код>  exec <shell-команда, stdout уходит в телефон>
# *           — любой код (fallback: эхо, вшито в демоне)

*102# exec curl -s -m 5 'wttr.in/Bryansk?format=%C+%7C+%t+%7C+wind+%w+%7C+hum+%h'
*103# exec /root/VOICE/quote.sh
*100# text Welcome to my own GSM network!
```

Правила формата:

- строки с `#` в начале и пустые игнорируются;
- код — точное совпадение; приоритет точного совпадения над `*` — по
  порядку строк в файле;
- ответ вычищается от не-GSM-символов (`sanitize_gsm7`): всё, что не входит
  в 7-битный GSM-алфавит, заменяется пробелом. **Кириллица в ответах пока
  не работает** — нужен UCS-2 (см. «Развитие» внизу).

## Шаг 5. Создать /root/VOICE *(мой путь, у вас другой)*/quote.sh

```bash
mkdir -p /root/VOICE
nano /root/VOICE/quote.sh
chmod +x /root/VOICE/quote.sh
```

Содержимое:

```sh
#!/bin/sh
QUOTES="Imagination is more important than knowledge. - A.Einstein|I have not failed. I have just found 10000 ways that won't work. - T.Edison|The important thing is not to stop questioning. - A.Einstein|Any sufficiently advanced technology is indistinguishable from magic. - A.C.Clarke|Somewhere, something incredible is waiting to be known. - C.Sagan|The best way to predict the future is to invent it. - A.Kay|Per aspera ad astra. - Seneca"
N=$(echo "$QUOTES" | tr '|' '\n' | wc -l)
I=$(( $(date +%s) % N ))
echo "$QUOTES" | tr '|' '\n' | sed -n "$((I+1))p"
```

Цитаты хранятся через `|`, выбор по времени суток — псевдослучайно.
Скрипт написан в POSIX sh и работает под dash (важно: popen демона запускает
`/bin/sh`, и это dash, а не bash — массивы bash и `$RANDOM` там не работают).

## Шаг 6. Маршруты USSD в HLR (критический шаг!)

Без этого шага трубка покажет тишину на любые коды, кроме уже
промаршрутизированных: MSC с августа 2018 не обрабатывает USSD сам — он
передаёт их в HLR, а HLR раздаёт их по префиксным маршрутам. Всё, что не
попало под маршрут, HLR **молча отбрасывает**.

Зайти в VTY HLR:

```bash
telnet 127.0.0.1 4258
enable
show running-config
```

Найти секцию `hlr` и точное имя EUSE (строка `euse <ИМЯ>`). В нашем случае —
`foobar-00-00-00-00-00-00`. Имя копировать из `show running-config`, не из
лога демона!

Добавить маршруты:

```
configure terminal
hlr
 ussd route prefix *100# external foobar-00-00-00-00-00-00
 ussd route prefix *102# external foobar-00-00-00-00-00-00
 ussd route prefix *103# external foobar-00-00-00-00-00-00
 ussd default-route external foobar-00-00-00-00-00-00
end
write file
```

- `default-route` отправляет в EUSE **любой** код без явного маршрута — новые
  USSD-сервисы после этого не требуют правки HLR.
- `write file` сохраняет всё накопленное в VTY в `osmo-hlr.cfg`, включая
  конфигурацию, сделанную ранее через telnet.
- Встроенные маршруты `*#100#` (свой MSISDN) и `*#101#` (свой IMSI) не
  трогать — они полезны при отладке SIM.

Проверить сохранность:

```
show running-config
```

В секции `hlr` должны быть строки `ussd route prefix ...` и
`ussd default-route ...`. Для верности перезапустить osmo-hlr и убедиться,
что маршруты поднялись из конфига.

## Шаг 7. Запуск демона

```bash
~/osmo-hlr/src/osmo-euse-demo 127.0.0.1 4222
```

**ВАЖНО: запускать по полному пути.** Если запускать как `osmo-euse-demo`,
можно поймать старый бинарник из PATH — симптомы: в логе тот же формат
ответа, но правила не работают (эхо вместо сервиса).

Ожидаемое в логе при старте:

```
GSUP connecting to 127.0.0.1:4222
connection done
```

Если коннектор ругается `Failed to connect(/tmp/...)` или не подключается к
4222 — проверить, что osmo-hlr запущен и слушает 4222.

## Шаг 8. Проверка

1. На трубке набрать `*100#` — на дисплее должно появиться
   `Welcome to my own GSM network!`.
2. Набрать `*102#` — погода, например
   `Light drizzle | +1 C | wind 12km/h | hum 99%`.
3. Набрать `*103#` — одна из цитат.
4. Набрать любой случайный код, например `*555#` — должно прийти эхо
   `You sent "*555#"`.

Ожидаемый лог демона на один запрос:

```
osmo-euse-demo.c:193 Rx 250110242192157/0x2000001d: USSD SessionState=BEGIN, OpCode=ProcessUssReq, '*100#'
osmo-euse-demo.c:174 Tx 250110242192157/0x2000001d: USSD Result(0, END, 'Welcome to my own GSM network!')
```

Если в логе демона нет ни `Rx`, ни `Tx` — запрос не долетел, см. грабли №1.

## Грабли, на которые уже наступили

| # | Симптом | Причина | Лечение |
|---|---------|---------|---------|
| 1 | Тишина на новых кодах (*100#, *104# и т.д.), в логе демона нет Rx | В HLR нет маршрута для этого префикса — HLR молча отбрасывает USSD | Добавить маршрут и/или `default-route` в VTY HLR (шаг 6) |
| 2 | Ответ «You sent ...» вместо сервиса после правок | Запущен старый бинарник из PATH | Запускать `~/osmo-hlr/src/osmo-euse-demo` по полному пути |
| 3 | `Syntax error: "(" unexpected` в логе, `Error: no output` | popen запускает `/bin/sh` = dash; dash не знает bash-массивов и `$RANDOM` | Писать скрипты в POSIX sh или шебанг `#!/bin/bash` |
| 4 | `Warning: pointer targets differ in signedness` при сборке | `req.ussd_text` объявлен как `uint8_t *` | Каст к `(const char *)` |
| 5 | Разовый `Error: no output` на *102# | curl к wttr.in вернул пустоту (обрыв сети) | Обычно само проходит; если регулярно — ретрай в скрипте погоды |
| 6 | «USSD запущен» на трубке и тишина, хотя в демоне Rx есть | Трубка перехватывает код из «профиля оператора» локально (*100# — баланс МТС) | Выбрать другой код для сервиса; для своей сети цифры ничего не значат |

## Развитие (не мешает текущей работе)

- **UCS-2 (кириллица).** 7-битный GSM-алфавит русских букв не содержит;
  нужна функция сборки facility IE в UCS-2 (взамен
  `gsm0480_gen_ussd_resp_7bit`), тогда в rules.conf можно писать по-русски.
- **Меню-сессия.** Один код с пунктами 1/2/3 — нужна обработка CONTINUE
  вместо только BEGIN (сейчас демо отвергает не-BEGIN сессии).
- **Кэш погоды.** Раз в 10 минут в файл, curl из кэша — чтобы сеть не ждала
  внешний запрос.
- **systemd-сервис** для демона с автозапуском вместо ручного запуска в tmux.
