> ## 🇷🇺 Что добавлено в этом форке (см. `contrib/astra/`)
>
> Форк содержит **полностью рабочую домашнюю GSM-станцию** (BSC+MSC+BTS)
> с дополнительными сервисами поверх Osmocom-стека:
>
> - **USSD-сервисы** через внешний EUSE: справочник абонентов, цитаты,
>   шаблон для своих правил — движок с hot-reload конфига.
>   Полностью: [contrib/astra/HOWTO/HOWTO_gsm_network.md, глава 1](contrib/astra/HOWTO/HOWTO_gsm_network.md)
> - **SMS-рассылки** (погода и др.) через VTY osmo-msc, по cron.
>   Глава 2 того же HOWTO.
> - **Переход на нативный osmo-trx-pluto** (прошивка Manawyrm):
>   готовый ramdisk, SD-набор для PlutoSky, файлы для jffs2, конфиги —
>   всё лежит в [contrib/astra/pluto/](contrib/astra/pluto/),
>   инструкция — глава 3 HOWTO. Проверено полугодом работы.
>
> **Начните отсюда: [contrib/astra/HOWTO/HOWTO_gsm_network.md](contrib/astra/HOWTO/HOWTO_gsm_network.md)**
>
> *(всё написано на русском)*

---

*(ниже — оригинальный README форка iliasam)*



This is a fork of OsmoTRX - https://github.com/osmocom/osmo-trx  
with added support of the SoapySDR  
See this article (in Russian): https://habr.com/ru/articles/1017672/  
  
This folder was added: https://github.com/iliasam/osmo-trx_soapy/tree/my_tests/Transceiver52M/device/soapy_trx  
  
You will need to have the SoapySDR library installed.
Check it before starting build: pkg-config --modversion SoapySDR   
  
Build:
cd osmo-trx_soapy  
autoreconf -fi  
./configure --without-uhd --without-lms --with-soapy-trx  
make -j5  
cd Transceiver52M  
./osmo-trx-soapy -C test1.cfg  
  
Tested only with a PlutoSDR-compatible transceiver - "OpenSourceSDRLab PlutoSky 7020".  
This library was used: https://github.com/pgreenland/SoapyPlutoSDR/tree/sdr_gadget_timestamping  
  
"Osmocom_configs" - is not a part of OsmoTRX, this is my own Osmocom configs for running Voice and EGE base station.  

"contrib/astra" - author's additions (not a part of OsmoTRX):
USSD services and SMS broadcast for a small home GSM network on osmocom.

- euse/osmo-euse-demo.c - patched osmo-euse-demo (from osmo-hlr sources):
  config-driven USSD rules engine. Rules are read from /etc/euse/rules.conf
  on every request (no recompile/restart needed): "code text <answer>" or
  "code exec <command>", stdout goes to the phone, non-GSM7 chars sanitized,
  wildcard fallback for unknown codes.
- euse/rules.conf.example - annotated example of the rules file.
- scripts/ - sample USSD backends: quote.sh (random quotes),
  ussd_weather.sh (wttr.in weather).
- sms/weatherSMS.sh - weather SMS broadcast to a subscriber list
  via osmo-msc VTY (for cron).
- HOWTO/ - two documents (in Russian): step-by-step USSD/EUSE setup guide
  and a practical HOWTO covering the whole home GSM network
  (USSD, SMS broadcast, osmo-trx-pluto notes).

See HOWTO/ for full setup instructions.

  
About OsmoTRX
=============

OsmoTRX is a software-defined radio transceiver that implements the Layer 1
physical layer of a BTS comprising the following 3GPP specifications:

* TS 05.01 "Physical layer on the radio path"
* TS 05.02 "Multiplexing and Multiple Access on the Radio Path"
* TS 05.04 "Modulation"
* TS 05.10 "Radio subsystem synchronization"

OsmoTRX is originally based on the transceiver code from the
[OpenBTS](https://osmocom.org/projects/osmobts/wiki/OpenBTS) project, but setup
to operate independently with the purpose of using with non-OpenBTS software and
projects, specifically within the Osmocom stack.  Used together with
[OsmoBTS](https://osmocom.org/projects/osmobts/wiki) you can get a pretty
standard GSM BTS with Abis interface as per the relevant 3GPP specifications.

Homepage
--------

The official homepage of the project is
<https://osmocom.org/projects/osmotrx/wiki/OsmoTRX>

GIT Repository
--------------

You can clone from the official osmo-trx.git repository using

        git clone https://gitea.osmocom.org/cellular-infrastructure/osmo-trx`

There is a web interface at <https://gitea.osmocom.org/cellular-infrastructure/osmo-trx>

Documentation
-------------

Doxygen-generated API documentation is generated during the build process, but
also available online for each of the sub-libraries at User Manual for OsmoTRX
can be generated during the build process, and is also available online at
<https://ftp.osmocom.org/docs/latest/osmotrx-usermanual.pdf>.

Mailing List
------------

Discussions related to OsmoTRX are happening on the openbsc@lists.osmocom.org
mailing list, please see <https://lists.osmocom.org/mailman/listinfo/openbsc>
for subscription options and the list archive.

Please observe the [Osmocom Mailing List
Rules](https://osmocom.org/projects/cellular-infrastructure/wiki/Mailing_List_Rules)
when posting.

Contributing
------------

Our coding standards are described at
<https://osmocom.org/projects/cellular-infrastructure/wiki/Coding_standards>

We us a gerrit based patch submission/review process for managing contributions.
Please see <https://osmocom.org/projects/cellular-infrastructure/wiki/Gerrit>
for more details

The current patch queue for OsmoTRX can be seen at
<https://gerrit.osmocom.org/q/project:osmo-trx+status:open>
