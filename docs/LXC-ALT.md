# ALT p11: Plasma Wayland в непривилегированном LXC без PLM

**Для новой установки с нуля используйте [единую ручную инструкцию](MANUAL-ALT-P11-LXC.md).**
Подробности реализации — [брокер](LXC-BROKER.md). Персональный ACL
к `/etc/tcb` из первоначального direct-PAM эксперимента отменён: он давал
возможность менять собственную shadow-запись напрямую. Брокер работает без него.

**Следующий этап реализован:** [многопользовательский брокер без PLM](LXC-BROKER.md).
Эта страница описывает базовую подготовку и первоначальный direct-профиль
с заранее запускаемым пользователем. Брокер использует его компоненты, но
запускает рабочие столы только после PAM-входа.

16 декабря 2026 года проверен прямой RDP-вход через Apache Guacamole в
**непривилегированный контейнер ALT p11 на ALT PVE**. PLM выключен.
Это дополнительный экспериментальный профиль runtime, не замена основному
многопользовательскому стенду проекта.

[Дополнительное исправление ложного Low Memory в ALT и сообщений PipeWire при resize](LXC-DIAGNOSTICS-20261216.md).

## Что подтверждено

| Проверка | Результат |
| --- | --- |
| Контейнер без привилегий | `unprivileged: 1`, UID/GID `0 → 100000`, диапазон 65536 |
| Холодный старт | `pct shutdown` / `pct start`, затем успешный RDP-вход; PLM inactive |
| Авторизация | Пароль текущей Linux-учётки, PAM/TCB, транспорт TLS; неверный пароль отклонён |
| Управление | Мышь, KRunner, запуск Kate и ввод контрольного текста через Guacamole |
| Повторный вход | Тот же Kate PID 844 и несохранённый текст после отключения и нового подключения |
| Обрыв TCP | Принудительно закрыт только тестовый RDP-сокет; Guacamole зафиксировал `Connection reset by peer`; после обновления страницы тот же Kate принимает новый текст |
| Display Control | KWin реально менял режим: 1152×648 → 648×404 → 456×346 → 1152×648; изображение и ввод продолжали работать |
| Сборка | KRdp/KPipeWire, четыре регрессионные проверки; чистое повторное применение серии патчей |

Размеры небольшие из-за масштаба/DPI браузерного клиента. Это проверка изменения
реального виртуального выхода, не тест производительности 4K.
Сохранение процесса относится к обрыву связи, **не к перезагрузке ОС**.
Перед холодным стартом документ был сохранён, после него открыт вручную.

[Сводка измерений и изображение](LXC-ALT-TEST-20261216.md).

## Архитектура и границы

`systemd → пользовательский Plasma Wayland → KRdp → TLS/PAM → Guacamole`.

Системная служба заранее запускает **один заданный пользовательский сеанс**.
Это автоматический запуск рабочего стола службой, без графического greeter и
без PLM. Пароль проверяется при RDP-подключении. Это пока не запуск произвольной
учётки по первому запросу и не два независимых пользователя на одном порту.
Для такого режима потребуется отдельный брокер аутентификации и жизненного
цикла сеансов. Несколько контейнеров могут иметь каждый свой адрес и профиль
Guacamole, но такой вариант здесь не испытывался.

Используется встроенная проверка KRdp `SystemUserEnabled`: она принимает только
пользователя, от имени которого запущен KRdp. NLA этого лабораторного проекта
проверяет отдельный статический транспортный секрет, поэтому для прямого
Linux/PAM-входа в этом профиле выбран **TLS**, `PLASMA_RDP_LAB_NLA=0`.
Пароль не передаётся в argv KRdp и не записывается в `krdpserverrc`.

Новый патч PAM завершает каждый успешный `pam_start` вызовом `pam_end`, передаёт
имя пользователя сразу и использует UTF-8. `PLASMA_RDP_PAM_SERVICE` позволяет
выбрать профиль; без переменной сохраняется прежний `login`. Информационные
сообщения PAM не считаются ошибкой разговора. Изменение не включает PAM-вход
автоматически для существующего PLM runtime.

## Проверенный стенд

- ALT PVE `pve-manager 9.1-4/alt1`, ядро хоста `6.18.19-6.18-alt1`, x86_64.
- Официальный ALT p11 systemd rootfs, образ от октября 2026 года:
  [каталог образов](https://download.basealt.ru/pub/distributions/ALTLinux/images/p11/cloud/x86_64/),
  файл `alt-p11-rootfs-systemd-x86_64.tar.xz`.
- SHA-256: `16c918a28806c64fd75b7b06ac4e930d24d900bc4ab478461630f9917f7ed0ad`,
  совпал с опубликованным по HTTPS `SHA256SUM`. Подпись GPG не проверена:
  ключ подписи отсутствовал в локальном keyring. Не выдаём сверку хеша за
  криптографическую проверку издателя.
- systemd 258.9, Plasma/KWin 6.7.6, Qt 6.11.3, FreeRDP/WinPR 3.33.1;
  изменённые исходники KRdp/KPipeWire проекта закреплены на 6.7.4.
- Два CPU, лимит RAM 4096 МиБ, swap 1024 МиБ, ZFS rootfs с квотой 32 ГиБ.
- `nesting=1`; не включались privileged, keyctl, mknod, fuse или `unconfined`.
- AppArmor и SELinux **уже не были активны на этом ALT PVE** до эксперимента.
  Работа под enforcing AppArmor обычного Debian PVE не проверена.

## 1. Контейнер и устройства — на хосте PVE

Создайте отдельный одноразовый CT из официального systemd rootfs, `ostype=altlinux`,
`unprivileged=1`, `features=nesting=1`, с сетью, доступной Guacamole.
Сначала проверьте ресурсы хоста и текущие устройства. Модуль загружает хост:

```sh
modprobe vgem
ls -l /dev/dri /dev/udmabuf
for d in /sys/class/drm/card* /sys/class/drm/renderD*; do
    test -e "$d/device/driver" && readlink -f "$d/device/driver"
done
```

Номера VGEM **не постоянны**. В нашем стенде VGEM дал `card0` и `renderD129`,
а физическая карта — `card1` и `renderD128`. Проброшены только VGEM primary,
**его render-node**, и `/dev/udmabuf`. Физическую карту и весь `/dev/dri`
передавать не требуется. Для gid 450 внутри CT предварительно проверьте, что
он свободен. Пример **только для совпадающих устройств и выбранного CTID**:

```sh
CTID=20010
pct set "$CTID" --dev0 path=/dev/dri/card0,uid=0,gid=450,mode=0660
pct set "$CTID" --dev1 path=/dev/udmabuf,uid=0,gid=450,mode=0660
pct set "$CTID" --dev2 path=/dev/dri/renderD129,uid=0,gid=450,mode=0660
```

Используется PVE `devN` с UID/GID контейнера; не делайте глобальный `chmod 666`
или `chown` физических узлов. VGEM — устройство ядра хоста, поэтому это всё же
доступ к выбранным интерфейсам общего ядра, не аппаратная изоляция уровня ВМ.
Render-node необходим: без него в этом срезе Qt Quick/Plasma падали при EGL
инициализации даже при рабочем dumb-buffer на primary-node.

### Особенность ALT PVE 9.1-alt с ZFS rootfs

При первом старте корень ФС оказался `65534:65534` внутри CT, хотя вложенные
каталоги были root. `systemd-tmpfiles` отвергал путь `/(nobody) → /tmp(root)`;
Xwayland не мог найти `/tmp/.X11-unix`.

Причина найдена в `PVE::LXC::mountpoint_insert_staged`: владелец staging-каталога
переносится на смонтированный rootfs. Только для этого остановленного CT со
стандартной картой `0 → 100000` исправлены **два корневых каталога**:

```sh
# Сначала остановить свой CT, проверить его rootfs, uid_map/gid_map и реальные пути!
# Это пример путей нашего стенда, НЕ универсальная команда для любого PVE.
chown 100000:100000 /var/lib/lxc/20010/rootfs
chown 100000:100000 /Digma1/subvol-20010-disk-0
```

Без `-R`. Владельцев вложенных файлов менять не нужно. После холодного старта
`pct exec 20010 -- stat -c '%u:%g' /` должен показывать `0:0`.
Не исправляйте таким способом заведомо другую карту UID/GID, bind mounts или
другие гости. Глобальный код PVE не менялся.

## 2. Пакеты и сборка — внутри CT

Используйте только репозитории одной ветки ALT. Общие шаги получения исходников
и установки зависимостей: [ALT-BUILD.md](ALT-BUILD.md), разделы 1–2.
Список теперь включает `freerdp3` и `xfreerdp3`: CMake WinPR импортирует
`winpr-makecert` и `winpr-hash`, без этих исполняемых файлов конфигурация падала
даже при установленных `*-devel`.

При `pct exec` проверьте `TMPDIR`: у root наследовался несуществующий
`/tmp/.private/root`, из-за чего posttrans alternatives вернул ошибку после
установки пакетов. До APT задайте существующий приватный каталог:

```sh
install -d -m 0700 /root/kde-lxc-tmp
export TMPDIR=/root/kde-lxc-tmp
apt-get update
# Если установка уже упала именно на alternatives после отсутствующего TMPDIR:
# alternatives-validate
# alternatives-update
# apt-get check
```

Обычный пользователь собирает без root:

```sh
mkdir -p "$HOME/.cache/plasma-rdp-build-tmp"
chmod 700 "$HOME/.cache/plasma-rdp-build-tmp"
export TMPDIR="$HOME/.cache/plasma-rdp-build-tmp"
export LANG=C.UTF-8
python3 scripts/prepare.py --output build/direct-sources
PLASMA_RDP_DIRECT_SESSION=1 JOBS=2 bash scripts/build-kde.sh "$PWD/build/direct-sources"
bash scripts/check-regressions.sh "$PWD/build/direct-sources"
PLASMA_RDP_DIRECT_SESSION=1 bash scripts/stage-kde.sh \
    "$PWD/build/direct-sources" "$PWD/build/direct-stage"
```

Этот профиль не собирает и не устанавливает PLM/greeter. `prepare.py` по-прежнему
проверяет и подготавливает общую серию исходников. Каталоги назначения должны
быть новыми. Не запускайте здесь `runtime/install-handover.sh`.

## 3. Минимальный runtime — root внутри отдельного CT

Следующие команды запускаются из корня репозитория в **bash от root**.
Они рассчитаны на нового лабораторного пользователя `rdp-lab`.
Если пользователь/группа уже существуют, сначала проверьте их назначения.

```sh
apt-get install plasma-workspace plasma-desktop pipewire wireplumber \
    plasma6-libkscreen-utils plasma6-integration openssl acl kate konsole
groupadd -g 450 plasma-rdp-render
useradd -m -s /bin/bash -G plasma-rdp-render rdp-lab
passwd rdp-lab

cp -a --no-preserve=ownership build/direct-stage/opt/. /opt/
install -Dm755 runtime/lxc/start-direct-session.sh /usr/local/libexec/plasma-rdp-direct-session
install -Dm755 runtime/lxc/start-direct-server.sh /usr/local/libexec/plasma-rdp-direct-server
install -Dm644 runtime/lxc/plasma-rdp-session@.service /etc/systemd/system/plasma-rdp-session@.service
install -Dm644 runtime/lxc/plasma-rdp-direct.service /etc/systemd/user/plasma-rdp-direct.service
install -Dm644 runtime/lxc/plasma-rdp-direct.tmpfiles /etc/tmpfiles.d/plasma-rdp-direct.conf
install -Dm644 runtime/lxc/plasma-rdp.pam.alt /etc/pam.d/plasma-rdp
install -Dm644 runtime/krdp-display.desktop /usr/share/applications/org.kde.krdpserver.desktop
systemd-tmpfiles --create /etc/tmpfiles.d/plasma-rdp-direct.conf
systemctl --global enable pipewire.socket wireplumber.service
```

В первоначальном direct-PAM испытании использовался персональный ACL прохода
в `/etc/tcb`. При финальной проверке обнаружено, что он позволяет пользователю
не только читать, но и менять собственную shadow-запись в обход политики.
Рецепт ACL удалён из инструкции. **Не применяйте его.** Для актуального входа
без PLM используйте [брокер](LXC-BROKER.md): root-frontend проверяет PAM,
backend проверяет отдельный одноразовый TLS-секрет. Enrollment удаляет старое
персональное правило для выбранных пользователей и сохраняет его копию.

Остальные команды ниже описывают исторический direct-runtime; сами по себе
они не устраняют ограничение TCB для PAM обычного пользователя.

Настройте пользователя и сертификат. По умолчанию сервер слушает **только
127.0.0.1**. Для Guacamole на другом хосте явно задайте адрес интерфейса CT:

```sh
u=rdp-lab
h=$(getent passwd "$u" | cut -d: -f6)
RDP_ADDRESS=192.168.1.65 # заменить на фактический адрес вашего контейнера
RDP_PORT=3389
install -d -o "$u" -g "$u" -m700 "$h/.config" "$h/.local/state/plasma-rdp-direct"
install -d -o "$u" -g "$u" "$h/.config/systemd/user/plasma-kwin_wayland.service.d" \
    "$h/.config/systemd/user/plasma-rdp-direct.service.d" \
    "$h/.config/systemd/user/plasma-workspace-wayland.target.wants"
install -m644 -o "$u" -g "$u" runtime/user-kwin.conf \
    "$h/.config/systemd/user/plasma-kwin_wayland.service.d/virtual.conf"
cat > "$h/.config/krdpserverrc" <<'CONFIG'
[General]
SystemUserEnabled=true
Users=
Autostart=false
CONFIG
cat > "$h/.config/systemd/user/plasma-rdp-direct.service.d/listen.conf" <<CONFIG
[Service]
Environment=PLASMA_RDP_DIRECT_ADDRESS=$RDP_ADDRESS
Environment=PLASMA_RDP_DIRECT_PORT=$RDP_PORT
CONFIG
ln -s /etc/systemd/user/plasma-rdp-direct.service \
    "$h/.config/systemd/user/plasma-workspace-wayland.target.wants/plasma-rdp-direct.service"
chown -R "$u:$u" "$h/.config/systemd" "$h/.config/krdpserverrc"
chmod 600 "$h/.config/krdpserverrc"
runuser -u "$u" -- openssl req -x509 -newkey rsa:2048 -nodes -days 7 \
    -subj /CN=plasma-rdp-lab -addext "subjectAltName=IP:$RDP_ADDRESS" \
    -keyout "$h/.local/state/plasma-rdp-direct/key.pem" \
    -out "$h/.local/state/plasma-rdp-direct/cert.pem"
chmod 600 "$h/.local/state/plasma-rdp-direct/"*.pem
# Только в отдельном CT: не применять к рабочему локальному входу.
if systemctl cat plasmalogin.service >/dev/null 2>&1; then
    systemctl disable --now plasmalogin.service
fi
systemctl daemon-reload
systemctl enable --now plasma-rdp-session@rdp-lab.service
```

В контейнере нет других DRM-устройств, поэтому обход выбора GPU через
`libprefer-vgem.so` из инструкции UTM здесь не понадобился.

## 4. Guacamole и контроль

Отдельное подключение RDP: адрес CT, порт 3389, пользователь `rdp-lab`, его
Linux-пароль, **Security mode = TLS**, Resize method = Display update.
Статический транспортный пароль PLM и NLA здесь не используются.

В одноразовом стенде использован self-signed сертификат и `ignore-cert=true`
**только у этого нового подключения**. Это не рекомендуемая установка для
эксплуатации: установите доверенный сертификат или настройте его проверку
клиентом. Другие подключения и глобальные настройки Guacamole не менялись.

```sh
systemctl is-active plasma-rdp-session@rdp-lab.service
systemctl is-active plasmalogin.service # inactive / unit not found
ss -ltnp 'sport = :3389'
journalctl -b --grep='pam_tcb.*plasma-rdp:auth|pam_authenticate|KRdp:'
runuser -u rdp-lab -- env XDG_RUNTIME_DIR=/run/user/1001 \
    DBUS_SESSION_BUS_ADDRESS=unix:path=/run/user/1001/bus \
    WAYLAND_DISPLAY=wayland-0 QT_QPA_PLATFORM=wayland kscreen-doctor -o
```

В последней команде UID и имя Wayland-сокета нужно сверить с вашим пользователем.
Проверяйте также неверный пароль: наличие рабочего стола после правильного
входа само по себе не доказывает работу проверки пароля.

## Что осталось

- Динамический брокер для произвольных пользователей, два независимых сеанса
  на одном адресе и создание сеанса после успешной аутентификации.
- Часовая нагрузка, повторные циклы и оценка накопления RSS/PSS именно в LXC.
  В коротком прогоне KRdp после подключений/resize имел RSS примерно 118–131 МиБ;
  этих данных недостаточно для вывода об отсутствии утечки.
- Windows App в этом LXC-прогоне не проверялся.
- Графический агент polkit исправлен настройкой сеанса до открытия PAM.
  [Проверка пароля и отмены](#polkit-регистрация-графического-сеанса).
- UPower в контейнерном профиле отключён: проверены холодный старт Plasma,
  Guacamole и открытие/сохранение файлов Kate без прежнего тайм-аута.
  [Результат и обратимая настройка](#upower-в-rdp-контейнере).
- Plasma показывала предупреждение Low Memory. После холодного старта замер
  давал около 660 МиБ памяти cgroup и 3.4 ГиБ MemAvailable при лимите 4 ГиБ;
  причину предупреждения отдельно не установили.
- Проверка на других ядрах, ветках ALT и Debian PVE с enforcing AppArmor.

Для остановки стенда остановите `plasma-rdp-session@rdp-lab.service` и завершите
только лабораторный user manager либо выключите весь собственный CT. Остановка
службы запуска не гарантирует завершение приложений, уже перенесённых в
`user@UID.service`. При удалении стенда удалите и его отдельный профиль Guacamole.
Чужие ВМ/CT, физические GPU и прежние пользовательские подключения не относятся
к этому стенду.


## UPower в RDP-контейнере

Дополнительная проверка 16 декабря 2026: в этом стенде UPower не требуется для
Plasma/KWin/KRdp и работы с файлами в Kate. Отдельный пакет PowerDevil здесь не
установлен; результат не является проверкой всех компонентов полного desktop.

Пакет UPower был `disabled`, но это не мешало D-Bus активировать его по запросу
KDE. Из-за `PrivateUsers=yes` запуск завершался ошибкой USER namespace, а D-Bus
ждал 25 секунд. Проверен более простой вариант: запретить запуск только этой
службы в отдельном RDP-контейнере. Общую защиту systemd/LXC менять не нужно.

```sh
# root внутри своего контейнера; для обычного ПК/ноутбука не применять
systemctl mask --now upower.service
systemctl reset-failed upower.service
```

Пакеты и библиотеки не удаляются, vendor unit не редактируется. Для отмены
достаточно `systemctl unmask upower.service`: исходное состояние этого стенда
было disabled, запуск по запросу D-Bus вновь станет возможен.

Проверка фактической активации:

```sh
time timeout 32 busctl --system call org.freedesktop.UPower \
    /org/freedesktop/UPower org.freedesktop.DBus.Properties GetAll s org.freedesktop.UPower
```

До изменения: ошибка `service_start_timeout=25000ms`, elapsed **25.03 s**.
После маскирования: `Unit upower.service is masked`, elapsed **0.00 s**
с точностью внешней утилиты time. Ошибка здесь ожидаема: сервис отсутствует,
клиент получает ответ сразу. Запросы KDE к UPower всё ещё видны в журнале,
но повторных запусков процесса и ожидания 25 секунд в проверках нет.

Через Guacamole свежезапущенный Kate открыл файловый диалог, прочитал старый
файл и сохранил новый `upower-disabled-check.txt`. Диалоги наблюдались уже через
4.4 и 4.3 секунды после нажатия. После `pct shutdown` / `pct start` снова
успешны RDP-вход, запуск Kate и открытие файла; первый файловый диалог был виден
через 5 секунд после нажатия. Это верхние границы по снимкам автоматизации,
а не точное измерение времени отрисовки.

После холодного старта: UPower masked/inactive, процесса upowerd нет,
Plasma-сеанс active. В журнале D-Bus немедленные отказы masked вместо тайм-аутов.
Настройка оставлена только в тестовом CT. Polkit и предупреждение Low Memory
этим изменением не исправлялись.

![Kate без UPower после холодного старта](evidence/lxc-alt-20261216/guac-upower-cold-dialog.png)


## Polkit: регистрация графического сеанса

Дополнительное исправление 16 декабря 2026: системная служба открывала PAM
раньше, чем `start-direct-session.sh` экспортировал параметры графического
сеанса. В результате logind регистрировал `Class=background`,
`Type=unspecified`, пустой Desktop. KDE-агент, запускаемый пользовательским
systemd, завершался с `Cannot create unix session: No session for pid`.

В `runtime/lxc/plasma-rdp-session@.service` добавлено **до запуска скрипта**:

```ini
[Service]
Environment=XDG_SESSION_TYPE=wayland
Environment=XDG_SESSION_CLASS=user
Environment=XDG_SESSION_DESKTOP=KDE
Environment=XDG_CURRENT_DESKTOP=KDE
```

systemd передаёт окружение в PAM перед `pam_open_session`; `pam_systemd`
получает параметры при регистрации. Одного экспорта тех же переменных внутри
ExecStart-скрипта было недостаточно. После изменения и холодного запуска CT
logind показывает `Class=user`, `Type=wayland`, `Desktop=KDE`, `Active=yes`;
KDE-агент работает без прежней ошибки. Изменять пакетный агент, общие PAM-правила
или правила разрешения административных действий не понадобилось.

Для уже установленного профиля установите новую версию только этой службы:

```sh
install -m644 runtime/lxc/plasma-rdp-session@.service \
    /etc/systemd/system/plasma-rdp-session@.service
systemctl daemon-reload
```

Затем сохраните документы и перезапустите **свой тестовый контейнер**.
Простая перезагрузка unit-файла не меняет уже зарегистрированную PAM-сессию.
Проверяйте фактический идентификатор сеанса, не рассчитывайте всегда на `c1`:

```sh
loginctl list-sessions
loginctl show-session c1 -p Class -p Type -p Desktop -p Active -p Remote
journalctl -b --grep='polkit|unix session'
```

### Проверка через Guacamole

Для проверки создана временная отдельная action
`org.kde.plasma-rdp.lab.authenticate` с `auth_self` во всех трёх состояниях
any/inactive/active. Она не связана ни с одной системной операцией.
`pkcheck --allow-user-interaction` запущен обычным пользователем из Konsole
в реальном RDP-сеансе. Проверялась только авторизация, без изменения настроек ОС.

- Появился графический запрос KDE, `Authenticating as rdp-lab`.
- Заведомо неверный пароль: красное сообщение `Authentication failure`;
  журнал PAM/TCB подтвердил отказ.
- Правильный Linux-пароль: PAM/TCB подтвердил вход, `pkcheck` завершился с 0.
- Новый запрос снова потребовал пароль: временного разрешения `*_keep` не было.
  Нажатие «Отмена» дало `Not authorized`, `pkcheck` завершился с 1.
- Отдельно штатная action `org.freedesktop.hostname1.set-hostname` осталась
  `auth_admin_keep`; запрос без интерактивной авторизации завершился с 2
  (`Authorization requires authentication`). Сам hostname не изменялся.
- Пользователь остался только в своей основной группе и `plasma-rdp-render`.
  Тестовые action и скрипт удалены после проверки; общих разрешающих rules не добавляли.

Авторизация своей учёткой в тестовой `auth_self` action не означает права
администратора: штатные операции по-прежнему следуют своим политикам.

![Неверный пароль polkit отклонён](evidence/lxc-alt-20261216/guac-polkit-wrong-password.png)

![Успешная тестовая авторизация](evidence/lxc-alt-20261216/guac-polkit-authorized.png)

### Граница текущего профиля

Это по-прежнему заранее запущенный headless desktop одного фиксированного
пользователя. В logind он имеет `Remote=no`, без seat и tty: отдельная PAM-сессия
на каждое RDP-подключение пока не создаётся. Теперь к нему применяются штатные
политики активного пользовательского сеанса; это не проверка всех локальных
и удалённых административных политик. Для будущего брокера нужно отдельно
регистрировать удалённые сеансы и их происхождение. Исправление агента не
заменяет эту работу и не добавляет многопользовательский вход.
