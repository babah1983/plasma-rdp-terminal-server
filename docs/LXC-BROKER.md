# Многопользовательский RDP-брокер для ALT LXC без PLM

**Первый стенд с нуля:** [единая ручная инструкция](MANUAL-ALT-P11-LXC.md)
включает создание CT, все зависимости и собственный Guacamole. Эта страница
описывает устройство брокера и установку его компонентов в подготовленную среду.

Рабочий эксперимент от 16 декабря 2026: **один RDP-адрес, PAM-вход и запуск
отдельного Plasma Wayland по первому подключению каждого пользователя**.
Проверено через Guacamole в непривилегированном ALT p11 LXC на ALT PVE.
PLM не используется. Это дополнительный профиль проекта, не эксплуатационный релиз.

## Что работает

- После холодного запуска CT подняты только брокер и сервер аутентификации;
  `loginctl list-sessions` показывает `No sessions`. Автозапуска рабочих столов нет.
- Первый правильный Linux-пароль запускает Plasma нужного пользователя.
  Следующий вход возвращается в уже работающий рабочий стол.
- Два разных пользователя одновременно работают через один адрес и порт.
- Перезапуск брокера обрывает транспорт, но не KWin/KRdp/Kate. После нового
  подключения сохранились оба процесса Kate и несохранённые документы.
- Обрыв только TCP-транспорта B сохранил его Kate; A продолжал принимать ввод.
- «Выход» в Plasma завершает пользовательский сеанс. После выхода B его служба
  стала inactive, процессы KWin/KRdp исчезли; A и его Kate остались active.
  Новый вход B создал новый рабочий стол.
- Неверный пароль не создаёт сеанс. Вход B с паролем, содержащим кириллицу,
  прошёл на PAM frontend; backend получает только одноразовый секрет.
- В сеансе B проверено реальное изменение разрешения с живым вводом.
  Полный одновременный resize/fullscreen-прогон обоих клиентов ещё не выполнен.

[Первичный прогон, PID и изображения](LXC-BROKER-TEST-20261216.md) ·
[Часовой тест: 18 обрывов, resize и память](LXC-BROKER-HOUR-20261216.md).

## Как устроен вход

`клиент → TCP-маршрутизатор :3389 → TLS/PAM frontend :3390 → одноразовый токен → KRdp пользователя`.

Маршрутизатор разбирает только начальный X.224 пакет. Первое подключение
попадает на небольшой FreeRDP server, который проверяет переданные клиентом
Linux-логин/пароль через PAM. Затем root-контроллер запускает или находит
`plasma-rdp-session@USER.service`, ждёт пользовательский KRdp и выдаёт
одноразовый токен. Frontend отправляет RDP Server Redirection; клиент сам
переподключается **к тому же публичному адресу**, добавив токен маршрутизации.
Frontend также передаёт **отдельный одноразовый секрет** через LB_PASSWORD
внутри TLS. Пользовательский KRdp принимает только локальное соединение root,
проверяет имя владельца сеанса и погашает этот секрет у контроллера через
Unix-сокет. Linux-пароль пользовательскому KRdp не нужен.
Данные рабочего стола идут по зашифрованному соединению с пользовательским KRdp.

Это не перенос уже установленной TLS-сессии в другой процесс и не переключение
байтового TCP-потока посреди RDP-сеанса. Передача происходит механизмом RDP
redirection, который должен поддерживаться клиентом.

Компоненты:

- [auth-front.c](../runtime/broker/auth-front.c): только TLS, PAM и redirection;
  отдельный короткоживущий процесс на вход, максимум восемь одновременно.
  Поле пароля FreeRDP стирается после PAM, PAM handle закрывается; нет SAM,
  сохранённых Linux-паролей или статического
  общего транспортного секрета.
- [broker.py](../runtime/broker/broker.py): контроль запуска и маршрутизация;
  до 32 транспортов, максимум 20 записей сеансов, порты 3391–3410.
- [user-setup.sh](../runtime/broker/user-setup.sh): подготовка конфигурации
  выполняется **от имени пользователя**, без root, следующего ссылкам из home.
- [enroll-user.sh](../runtime/broker/enroll-user.sh): явное включение существующих
  выделенных учёток администратором. Пароли не создаёт и не меняет.

Routing token имеет 128 бит случайности, действует 45 секунд и используется
один раз. Он виден в начальном X.224 до TLS и **не является авторизацией**.
Для авторизации backend нужен независимый 256-битный одноразовый секрет,
переданный в LB_PASSWORD внутри TLS. Контроллер связывает его с UID, проверяет
срок 45 секунд и погашает один раз. Секреты хранятся только в памяти, не в JSON.
Неизвестный/истёкший/повторный токен отклоняется, без возврата на frontend.
Перед передачей RDP-пакета проверяется UID **установленного TCP-соединения**
по точному four-tuple в `/proc/net/tcp`. Это предотвращает попадание клиентских
данных к другому непривилегированному пользователю, занявшему внутренний порт.
Контрольный Unix-сокет запуска сеансов доступен только root, дополнительно
проверяется SO_PEERCRED. Второй сокет
`/run/plasma-rdp-broker-verify/verify.sock` доступен пользователям только для
погашения секрета: UID берётся из SO_PEERCRED, чужой UID/секрет отклоняется.
Этот API не запускает сеансов и не принимает команды или Linux-пароли.
KRdp проверяет также UID 0 владельца verify-сервера. Входящий непривилегированный
TCP-клиент backend отклоняет до создания RDP-контекста.

Корреспонденция USER/UID/port хранится в root-only
`/var/lib/plasma-rdp-broker/sessions.json`. Это позволяет перезапускать брокер
без перенумерации живых backend. Автоматическая переработка записей удалённых
учёток пока отсутствует; при смене UID контроллер отказывает до сверки администратором.

## Требования

Сначала подготовьте **отдельный тестовый CT** по [LXC-ALT.md](LXC-ALT.md):
непривилегированная карта UID/GID, nesting, только VGEM primary/render и udmabuf,
пакеты и сборка KRdp/KPipeWire (разделы 1–2). Runtime устанавливается ниже;
исторический шаг с ACL к TCB из direct-профиля повторять не нужно.
Ветка ALT — одна; смешивать p11/Sisyphus не требуется.

Брокер использует тот же системный шаблон запуска, но персональные экземпляры
не должны быть enabled при загрузке. Если ранее включили direct-сеанс по
инструкции, сохраните документы перед переключением и отключите его автозапуск.
Эксперимент рассчитан на выделенные desktop-учётки, а не на уже работающий
локальный KDE того же UID.

Нужны `libfreerdp3-devel`, `libwinpr3-devel`, `libpam0-devel`, C-компилятор и
pkg-config из [списка ALT](../scripts/alt-build-deps.txt). Библиотека
`freerdp-server3` поставляется этим набором. Использована FreeRDP 3.33.1.

## 1. Собрать обычным пользователем

Из корня обновлённой копии репозитория:

```sh
# KRdp/KPipeWire собрать и подготовить по LXC-ALT.md из новой версии серии патчей.
# Новый PAM-патч также исправляет декодирование Username/Password как UTF-8.
bash scripts/build-broker.sh
python3 tests/broker-routing.py
# На Linux, после prepare.py, дополнительная проверка реального UID TCP-peer:
c++ -std=c++17 -O2 -Wall -Wextra -Ibuild/direct-sources/krdp-6.7.4/src \
    tests/broker-peer-uid.cpp -o build/broker/broker-peer-uid
# Запуск этого теста от root создаёт только локальные тестовые сокеты:
# sudo build/broker/broker-peer-uid
```

Результат: `build/broker/plasma-rdp-auth-front`. Скрипт только компилирует;
пакеты, службы, группы и пароли он не меняет. На Linux выполняются все пять
проверок маршрутизации; на Mac проверка реального `/proc/net/tcp` пропускается.

## 2. Установить — root внутри CT

Команды запускаются из корня этой же копии репозитория в bash. Нужны уже
установленные `/opt/system-krdp-display`, `/opt/system-kpipewire-pool` и базовые
файлы `runtime/lxc` из этой версии, включая broker-патч KRdp.
Не запускайте PLM-установщик `runtime/install-handover.sh`.

Это команды первичной установки. При обновлении сохраните документы и
остановите собственные службы KRdp перед заменой их бинарных файлов/библиотек.
Проверьте, что GID 450 свободен или уже принадлежит `plasma-rdp-render`.
Для этого проверенного LXC-профиля UPower должен оставаться masked, как описано
в базовой инструкции.

```sh
# Если /opt ещё не установлен из текущего staging:
cp -a --no-preserve=ownership build/direct-stage/opt/. /opt/
getent group plasma-rdp-render >/dev/null || groupadd -g 450 plasma-rdp-render
install -Dm755 runtime/lxc/start-direct-session.sh /usr/local/libexec/plasma-rdp-direct-session
install -Dm755 runtime/lxc/start-direct-server.sh /usr/local/libexec/plasma-rdp-direct-server
install -Dm644 runtime/lxc/plasma-rdp-direct.service /etc/systemd/user/plasma-rdp-direct.service
install -Dm644 runtime/lxc/plasma-rdp.pam.alt /etc/pam.d/plasma-rdp
install -Dm644 runtime/lxc/plasma-rdp-direct.tmpfiles /etc/tmpfiles.d/plasma-rdp-direct.conf
install -Dm644 runtime/krdp-display.desktop /usr/share/applications/org.kde.krdpserver.desktop
systemd-tmpfiles --create /etc/tmpfiles.d/plasma-rdp-direct.conf
systemctl --global enable pipewire.socket wireplumber.service
install -d /usr/local/libexec/plasma-rdp-broker /usr/local/share/plasma-rdp-broker
install -m755 build/broker/plasma-rdp-auth-front /usr/local/libexec/plasma-rdp-auth-front
install -m644 runtime/broker/broker.py /usr/local/libexec/plasma-rdp-broker/broker.py
install -m644 runtime/dispatcher.py /usr/local/libexec/plasma-rdp-broker/rdp_transport.py
install -m755 runtime/broker/user-setup.sh /usr/local/libexec/plasma-rdp-user-setup
install -m755 runtime/broker/enroll-user.sh /usr/local/libexec/plasma-rdp-enroll-user
install -m644 runtime/user-kwin.conf /usr/local/share/plasma-rdp-broker/user-kwin.conf
install -m644 runtime/broker/plasma-rdp-auth.service /etc/systemd/system/
install -m644 runtime/broker/plasma-rdp-broker.service /etc/systemd/system/
install -m644 runtime/lxc/plasma-rdp-session@.service /etc/systemd/system/
```

При обновлении уже работающего frontend сначала остановите `plasma-rdp-auth`:
запущенный исполняемый файл нельзя безопасно перезаписывать на месте.
Остановка frontend остановит также требующий его брокер и разорвёт RDP-транспорт;
пользовательские desktop-службы от них не зависят и остаются работать.

Для Windows App дополнительно нужны сертификаты пользовательских backend с тем же
внешним IP, подписанные доверенным issuer. [Актуальный полный ручной рецепт](MANUAL-ALT-P11-LXC.md)
устанавливает helper и выпускает их до первого входа. Ключ frontend пользователям не передаётся.

Для лабораторного сертификата выберите **реальный IP CT**:

```sh
RDP_ADDRESS=192.168.1.65 # заменить на свой IP
install -d -m700 /etc/plasma-rdp-broker
# Выполнять при первичной установке, не затирать существующий рабочий сертификат.
openssl req -x509 -newkey rsa:2048 -nodes -days 7 \
    -subj /CN=plasma-rdp-broker-lab -addext "subjectAltName=IP:$RDP_ADDRESS" \
    -keyout /etc/plasma-rdp-broker/key.pem -out /etc/plasma-rdp-broker/cert.pem
chmod 600 /etc/plasma-rdp-broker/*.pem
install -d /etc/systemd/system/plasma-rdp-broker.service.d
cat > /etc/systemd/system/plasma-rdp-broker.service.d/listen.conf <<CONFIG
[Service]
Environment=PLASMA_RDP_LISTEN_ADDRESS=$RDP_ADDRESS
CONFIG
```

Без drop-in публичный маршрутизатор слушает только 127.0.0.1:3389.
Frontend всегда 127.0.0.1:3390, пользовательские backend — 127.0.0.1:3391–3410.
Закрытый ключ frontend должен оставаться root-only: не копируйте его в home
пользователей. Backend используют собственные пользовательские ключи.

## 3. Включить пользователей и запустить

Учётки должны существовать, иметь UID ≥1000 и нормальный shell. Имена пока
ограничены строчными ASCII-буквами, цифрами, `_` и `-`, до 32 символов.
Создать новые выделенные учётки и задать им пароли можно штатными `useradd`/`passwd`.
Затем:

```sh
bash runtime/broker/enroll-user.sh rdp-lab rdp-lab-b
systemctl daemon-reload
systemctl enable plasma-rdp-broker.service
```

Скрипт добавляет только выбранные учётки в `plasma-rdp-users` и
`plasma-rdp-render` и отключает автозапуск их desktop unit. Он **удаляет**
оставшийся от раннего direct-эксперимента персональный ACL прохода в `/etc/tcb`,
если такой ACL есть. В актуальном брокере Linux-пароль проверяется root-frontend;
доступ пользователя к shadow не требуется.
Сохраняет ACL и список групп перед своим первым изменением в root-only
`/var/lib/plasma-rdp-broker/enrollment-backups/`.
Существующий процесс рабочего стола скрипт не останавливает.

Сохраните документы, отключите тестовые RDP-клиенты и перезапустите CT штатно
через PVE. Это устраняет конфликт со старым direct-сервером на :3389 и проверяет
отсутствие автозапуска пользователей. Не перезапускайте хост PVE.

```sh
systemctl is-active plasma-rdp-broker plasma-rdp-auth
loginctl list-sessions # до первого входа: No sessions
ss -ltnp | grep -E '3389|3390|339[1-9]'
```

Включайте только выделенных пользователей, которым разрешён RDP. Удаление из
группы не завершает уже работающий сеанс: для отзыва доступа завершите его
и существующие подключения отдельно. Реестр портов не удаляйте при живых сеансах.

## 4. Настроить клиент

Guacamole: RDP, адрес CT, **3389 для обоих пользователей**, собственные
Linux-логин/пароль каждого, Security mode **TLS**, Resize **Display update**.
Для ожидания первого старта использовался connection timeout 60000 мс.
NLA этот профиль не поддерживает: Linux-пароль проверяется PAM внутри TLS.

В испытаниях использован `ignore-cert=true` только в двух новых тестовых профилях.
Для эксплуатации требуется доверенная проверка сертификата frontend и каждого
backend с SAN публичного адреса; общий закрытый ключ между пользователями не
раздаётся. Автоматизация такой PKI здесь ещё не реализована.

Для Guacamole нужен ранее исправленный libguac renderer:
[сборка адаптера](../scripts/build-guacamole-adapter.sh) и
[пример отдельного daemon](../runtime/guacamole-resize-lab.service.example).
В итоговом стенде **только новые** профили A/B используют существующий отдельный
guacd на 127.0.0.1:14822 с `LD_PRELOAD=codex-guac-resize.so`.
На штатном daemon обнаружился чёрный участок A после переподключения;
после переключения на исправленный daemon участок исчез. Основной daemon
и прежние пользовательские профили не менялись.

После ошибки/обрыва проверенный путь восстановления — обновить страницу
подключения Guacamole. Повторное использование старого routing token не допускается.
Неверный пароль даёт серверный отказ; сообщение Guacamole может быть общим
«сервер недоступен», точная причина видна в PAM-журнале. Для Log Out в проверке
страницу клиента перевели на главную, чтобы клиент не начал новый вход сам
с сохранённым паролем по своему таймеру повторного подключения.

```sh
journalctl -b -u plasma-rdp-broker -u plasma-rdp-auth
journalctl -b --grep='pam_tcb.*plasma-rdp:auth'
loginctl list-sessions
```

## Текущие ограничения

- Проверены два пользователя в Guacamole, включая часовой прогон с обрывами,
  resize и измерениями памяти. Этот часовой прогон не проверял Windows App; его последующая короткая
  [приёмка двух сеансов](WINDOWS-APP-LXC-20261216.md) выполнена отдельно. Массовый
  одновременный вход и долговременная работа за пределами часа не проверены.
- На один UID используется один рабочий стол; несколько независимых desktop
  одного UID и конкурентные клиенты одного пользователя не проверены.
- PAM-вход рассчитан на обычный пароль: смена истёкшего пароля, интерактивная
  MFA, LDAP/AD и другие PAM-диалоги не испытаны.
- Шаблон создаёт logind `Class=user / Type=wayland / Desktop=KDE`, но
  `Remote=no`: PAM_RHOST/происхождение запроса ещё не передаётся из frontend
  в долговечную PAM-сессию systemd. Штатные политики активного пользователя
  сохраняются; полноценная регистрация удалённого входа — отдельная доработка.
- Root frontend и controller — новая доверенная поверхность. Есть ограничения
  числа процессов/транспортов/токенов и времени ожидания, но независимый security
  review и защита от перебора паролей сверх текущего PAM-стека не заявляются.
- Условия изоляции ALT PVE, исходный неактивный AppArmor/SELinux и доступ к
  VGEM/udmabuf остаются теми же, что в базовой инструкции LXC.
- Для ALT доступно [исправление ложного Low Memory и resize-захвата Progressive](LXC-DIAGNOSTICS-20261216.md).
  UPower остаётся masked, графический агент polkit работает благодаря исправленной регистрации сеанса.


## Миграция с ранней настройки TCB

Прежний direct-PAM эксперимент выдавал пользователю проход к `/etc/tcb`.
Поскольку собственная shadow-запись в TCB принадлежит самому пользователю,
это позволяло ему менять её напрямую, обходя политику смены/срока пароля.
Эта настройка **отменена** в брокерном профиле. Не выдавайте группы shadow/auth
или новые ACL к TCB для работы брокера. Скрипт enrollment сохраняет прежний ACL
и удаляет персональное правило только для выбранных выделенных учёток.

Проверка после миграции без чтения содержимого shadow:

```sh
getfacl -p /etc/tcb
runuser -u rdp-lab -- test -r /etc/tcb/rdp-lab/shadow
# Ожидается ненулевой exit code; вход через брокер при этом работает.
```

На стенде подтвердили закрытый доступ для обоих пользователей, новый вход,
сохранение Kate и работу штатного SUID helper polkit. Временная тестовая
polkit-action после проверки удалена.
