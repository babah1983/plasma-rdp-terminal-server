# Plasma RDP Terminal Server — experimental lab

An experimental KDE Plasma RDP terminal-server lab: one endpoint, persistent
Wayland sessions and dynamic resolution. Two profiles are available: a VM with
Plasma Login Manager, and an unprivileged ALT LXC with an on-demand PAM broker.

**Начать лабораторию ALT p11 LXC с нуля:** [единая ручная инструкция](docs/MANUAL-ALT-P11-LXC.md).
[Проверка инструкции на чистом CT](docs/MANUAL-ALT-P11-LXC-TEST-20261216.md).
Она включает создание CT, зависимости, сборку, Guacamole и два отдельных сеанса
без PLM и автологина. Исходники и архив пакетов закреплены по версии.
Проверены Guacamole и прямой Windows App: [исправление сертификатов и тест
двух сеансов Windows App](docs/WINDOWS-APP-LXC-20261216.md).
[Полный час в Windows App: 13 возвратов, resize и память](docs/WINDOWS-APP-HOUR-20261216.md).
[Устранение H.264 target not found и повторная проверка](docs/H264-SOURCE-STOP-20261216.md).
[Полный час на исправленной H.264-сборке](docs/WINDOWS-H264-HOUR-20261216.md).

Экспериментальный сервер сеансов KDE Plasma: один RDP-адрес, отдельные
Wayland-сеансы и возврат к открытым приложениям после обрыва. Это
исследовательский стенд, пока не готовое решение для эксплуатации в сети.

## Основа и авторство / Upstream and authorship

Основа — **KDE KRdp 6.7.4**, **Plasma Login Manager 6.7.4**,
**KPipeWire 6.7.4**, **FreeRDP** и **Apache Guacamole 1.6.0**.
Полные исходники четырёх изменяемых компонентов включены в `upstream/`.
Версии, ссылки на оригинальные архивы и SHA-256 записаны в
[upstream-sources.json](upstream-sources.json). Авторские заголовки и лицензии
оригинальных проектов сохранены.

**Доработки этого стенда, диагностика, патчи, интеграционные скрипты и инструкции
подготовлены ChatGPT/Codex (OpenAI) по заданию Владимира Гурьева
([babah1983](https://github.com/babah1983)).** Владимир сформулировал требования,
предоставил стенд и участвовал в клиентских испытаниях. Код сгенерирован и
изменён AI-ассистентом; независимая проверка человеком не заявляется.
Официальные backports Apache сохраняют собственное авторство, указанное в NOTICE.

The integration and modifications in this repository were implemented by
ChatGPT/Codex (OpenAI), at Vladimir Guriev's request. Upstream KDE, GNOME,
FreeRDP and Apache authors retain credit for their original work. This is an
independent experiment, not an official KDE or OpenAI product.

[Подробное происхождение и лицензии](NOTICE.md) · [Участники и роли](AUTHORS.md)

## Что добавлено

- Системный RDP-диспетчер с одноразовой маршрутизацией после PAM-входа.
- Headless greeter и два отдельных виртуальных сеанса KWin, `native-a` и `native-b`.
- Повторное подключение к существующему сеансу вместо перезапуска приложений.
- RDP Display Control и реальное изменение режима виртуального экрана KWin.
- Исправления времени жизни кадров и пула буферов программного энкодера KPipeWire.
- Исправление потерянных уведомлений рабочих потоков KPipeWire при остановке и смене разрешения; [диагностика ALT K](docs/ALT-K-RESIZE-FIX.md).
- Работа с PipeWire из потока владельца, полный первый Progressive-кадр,
  сохранение кадра при backpressure и отбрасывание старых поколений захвата.
- Исправление инвалидации заменяемого внешнего буфера Guacamole/libguac.
- [Backports Apache для совместимости Guacamole 1.6.0 с FreeRDP 3.33.1](docs/GUACAMOLE-FREERDP33.md).
- [Исправление координат мыши при resize постоянного захвата](docs/INPUT-GEOMETRY.md), с проверкой реально полученных Qt координат.

Дополнительный профиль: [многопользовательский брокер ALT LXC без PLM](docs/LXC-BROKER.md).
**Для новой лаборатории с нуля:** [единая ручная инструкция ALT p11 LXC + Guacamole](docs/MANUAL-ALT-P11-LXC.md).
Она включает создание CT, закреплённые источники пакетов и кода, сборку,
установку, два пользователя и проверку переподключений. Отдельный сервер Guacamole
или готовая сборочная среда не требуются.
Проверены PAM-вход через один RDP-адрес, запуск двух отдельных Plasma по первому
подключению, возврат к Kate и выход пользователя через Guacamole.
[Базовая подготовка LXC](docs/LXC-ALT.md) · [Результаты](docs/LXC-BROKER-TEST-20261216.md) ·
[Часовой тест двух сеансов: обрывы, resize и память](docs/LXC-BROKER-HOUR-20261216.md) ·
[Исправления Low Memory и PipeWire для ALT](docs/LXC-DIAGNOSTICS-20261216.md).

## Сборка и проверка

**Полный ALT p11 LXC стенд:** [ручная установка от rootfs до двух сеансов](docs/MANUAL-ALT-P11-LXC.md).

**Отдельная сборка на ALT Linux:** [подготовка среды и сборка](docs/ALT-BUILD.md).
Команды Debian ниже для ALT не подходят; названия development-пакетов отличаются.

[Инструкция для Debian sid](docs/BUILD.md) · [Архитектура и ограничения](docs/ARCHITECTURE.md)
· [Проверки и известные проблемы](docs/TESTING.md)
· [Проверка публикационной сборки](docs/BUILD-VERIFICATION.md)
· [Матрица дистрибутивов: ARM64 и будущий этап x86_64](docs/DISTRIBUTIONS.md)

Короткий путь **только для сборки**, без установки и перезапуска служб:

```sh
python3 scripts/prepare.py
bash scripts/build-kde.sh
bash scripts/stage-kde.sh
bash scripts/check-regressions.sh
```

`prepare.py` проверяет контрольные суммы исходников, копирует их в
`build/sources/` и применяет патчи. Отдельный каталог `build/stage/` содержит
готовый набор файлов для проверки перед установкой. Зависимости и применение
конфигурации описаны в инструкции; команды выше не устанавливают зависимости.

## Состояние основного профиля с PLM

Испытано в отдельной ARM64 ВМ UTM на Debian sid. Проверены Windows App и
Guacamole. Последний отдельный часовой прогон: два одновременных сеанса,
шесть TCP-обрывов, возврат к несохранённым документам Kate и смены разрешения.

Постоянные чёрные/устаревшие области в проверенном пути Guacamole устранены.
Один неполный переходный кадр восстановился самостоятельно; полностью
бесшовный resize не заявляется. Медиана активного RSS за час выросла на
3,57 МиБ в A и 10,16 МиБ в B; отключённый уровень после трёх обрывов не рос.
Отсутствие всех утечек памяти не доказано. [Числа и границы проверки](docs/TESTING.md).

Пока используются два заданных Linux-пользователя, один общий greeter и общий
тестовый транспортный секрет. Последовательность входа в greeter обслуживается
по одному клиенту. Внутренние порты закрыты для обычных процессов гостя и
слушают только loopback. Прямое открытие этих портов в LAN/Internet не проверено.

В репозитории нет образов ВМ, рабочих паролей, сертификатов/ключей стенда,
сетевых реквизитов или сырых эксплуатационных журналов.

## Лицензии

Новый самостоятельный интеграционный код и документация — [MIT](LICENSE).
Исходники и изменения файлов KDE сохраняют соответствующие GPL/LGPL/BSD-лицензии;
Guacamole — Apache-2.0. MIT не заменяет лицензии upstream. См. [NOTICE.md](NOTICE.md).
