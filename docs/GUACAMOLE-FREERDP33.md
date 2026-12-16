# Guacamole 1.6.0 и FreeRDP 3.33.1: совместимость чистого ALT p11

При подготовке ручной установки на чистом ALT p11 обнаружились две ошибки
штатного guacd 1.6.0. Прежний Guacamole-шлюз использовал FreeRDP 3.24.2;
перенос результата с него на свежую библиотеку оказался недостаточен.

## Вход завершался SIGABRT до PAM

Стек дочернего процесса:

```text
abort
winpr_int_assert
gdi_init_ex
Guacamole PreConnect
freerdp_connect
guac_rdp_client_thread
```

FreeRDP создаёт cache после согласования соединения. `gdi_init()` должен
вызываться из `PostConnect`; Guacamole 1.6.0 вызывал его из `PreConnect`.
Это [известная ошибка GUACAMOLE-2328](https://issues.apache.org/jira/browse/GUACAMOLE-2328),
проявляющаяся начиная с FreeRDP 3.31.0.

В [патче](../patches/guacamole-1.6.0-post-connect-gdi.patch) перенесены GDI,
pointer registration и update callbacks. Это адаптация официального
[исправления Stu Dixon](https://github.com/apache/guacamole-server/commit/ab36756b596520ae2a94cd4d25e406e0b5aa820b)
к закреплённому 1.6.0: сохранены его старые RAIL/SVC и Authenticate участки.

## После TCP-обрыва клиент удерживал старую картинку

После перезапуска брокера TCP-соединений уже не было, но два guacd продолжали
занимать примерно по 60% CPU внутри двухъядерного CT. Отладчик показал возврат
`0` из `guac_rdp_handle_events()`. Код записывал `wait_result = -1`, затем
перезаписывал его результатом нулевого ожидания в условии `do/while`.
Цикл продолжался, сообщение об отключении до браузера не доходило.

В [патче обработки ошибок](../patches/guacamole-1.6.0-event-error.patch)
собраны выбранные изменения Apache:

| Изменение | Upstream / автор |
| --- | --- |
| Выход из цикла после ошибки, проверка last_error | [GUACAMOLE-2221](https://github.com/apache/guacamole-server/commit/bf1b62d3c7a5aa3e76f45bd376491257e1f6c23a), pwgcz |
| Начальное значение disconnect flag | [GUACAMOLE-2255](https://github.com/apache/guacamole-server/commit/22e019344519b67ceeb31e13e4bd334d919cae90), Bradley Bennett |
| Abort при ошибке ожидания и перевод ошибки через общий helper | [GUACAMOLE-1938](https://github.com/apache/guacamole-server/commit/8b14025d47118ef13656ca2ffbdf26fe90342b3c), Steven T. Barnhart |

Последний commit перенесён **частично**: его отдельный алгоритм ожидания sign-off
при display-reconnect сюда не включён. Проверяемый профиль использует
`resize-method=display-update`.

Исходный код Apache и backport сохраняют Apache-2.0. Диагностику, адаптацию
патчей к 1.6.0, скрипт сборки и интеграцию выполнил Codex. Авторство официальных
исправлений принадлежит указанным участникам Apache, а не AI-ассистенту.

## Как собирается лабораторный daemon

`prepare.py` применяет эти backports вместе с прежним исправлением внешнего
буфера libguac. [build-guacamole.sh](../scripts/build-guacamole.sh) собирает
daemon, libguac и RDP plugin в staging с префиксом `/opt/plasma-rdp-guacamole`.
Он не устанавливает пакеты и не меняет службы.

Новые FreeRDP headers содержат deprecated declarations. Configure Guacamole
использует `-Werror` при проверке API; поэтому только deprecation warnings
оставлены предупреждениями через `-Wno-error=deprecated-declarations`.
Без этого проверки ошибочно не находили `VerifyCertificateEx`, `context` и
`LoadChannels`. Ошибки типов и несовместимые объявления остаются ошибками.

Отдельная [служба](../runtime/lxc/plasma-rdp-guacd.service) слушает только
`127.0.0.1:4822` и загружает собственные библиотеки через `LD_LIBRARY_PATH`.
Поскольку исправление renderer уже собрано в libguac, LD_PRELOAD для этого
профиля не используется. У работающего прежнего шлюза ничего не заменялось.

Последний опубликованный [релиз Apache](https://guacamole.apache.org/releases/)
на момент проверки — 1.6.0. Исправления из разработческой ветки не означают,
что они уже есть в пакетном релизе. Новая версия upstream без локальных
backports остаётся отдельным вариантом для приёмки. На работу прямого RDP
из Windows App патчи Guacamole не влияют.

## Приёмка исправленной связки

В новом ALT p11 CT с FreeRDP 3.33.1 проверены неверный PAM-пароль (сеанс
не создан), два правильных входа, возврат к прежним Kate PID 2056/2069,
настоящий TCP-обрыв перезапуском брокера и последующее переподключение.
Клиент стал сообщать об отключении, прежние guacd завершались. Изменение
режимов 1000×700/1200×800 подтверждено KScreen. Отдельно обнаружена и
[исправлена геометрия ввода KRdp](INPUT-GEOMETRY.md). Это короткая приёмка,
а не новый часовой тест или проверка массовой нагрузки.
