# Сборка на ALT Regular / Sisyphus

Это пошаговый путь сборки закреплённых исходников проекта 6.7.4 на ALT.
Для ALT используйте эту страницу вместо Debian-команд из BUILD.md.
История испытаний и ограничения RDP находятся в [ALT.md](ALT.md).
Пакеты разных веток ALT смешивать не нужно.
Для прямого входа без PLM в контейнере используйте отдельный
[профиль LXC](LXC-ALT.md), а не установщик из раздела 4.

## 1. Получить исходники

Команды выполняются в терминале обычного пользователя. `sudo` нужен только
для установки пакетов; CMake и компиляцию запускайте без `sudo`.

```sh
sudo apt-get update
sudo apt-get install git
git clone https://github.com/babah1983/plasma-rdp-terminal-server.git
cd plasma-rdp-terminal-server
```

Если репозиторий уже скачан, перейдите в него. Сначала проверьте
`git status`, чтобы не затереть свои изменения; в чистой копии используйте
`git pull --ff-only`. Все дальнейшие команды запускаются из корня репозитория,
где находятся README.md, scripts и upstream.

## 2. Установить сборочные зависимости

Готовый список пакетов находится в
[scripts/alt-build-deps.txt](../scripts/alt-build-deps.txt). Это имена пакетов
ALT, включая заголовки KDE Frameworks, FreeRDP, KPipeWire, Qt и FFmpeg.
Наличия самого рабочего стола KDE для сборки недостаточно.
`freerdp3` и `xfreerdp3` нужны также из-за импортируемых CMake-целей WinPR:
пакетные `winpr-makecert` и `winpr-hash` должны существовать.

Выполните в **bash** (если у вас другая оболочка, сначала запустите `bash`):

```sh
mapfile -t deps < scripts/alt-build-deps.txt
sudo apt-get -s install "${deps[@]}"
```

Посмотрите план: не должно быть неожиданного удаления рабочего стола или
переключения ветки. Затем установите тот же набор:

```sh
sudo apt-get install "${deps[@]}"
```

Список покрывает сборку и регрессионные проверки, а не установку готового
сервера. Установка пакетов не запускает наш RDP-сервер и не меняет PAM.
`apt-get build-dep` здесь не требуется: на ранее проверенных срезах ALT он
ошибочно пытался найти `rpmlib(FileDigests)` как обычный пакет.
`rpm -qp --requires` выводит требования SRPM для анализа, но сам их не
устанавливает. Пользователю больше не нужно вручную извлекать этот список.

## 3. Подготовить, собрать и проверить

```sh
mkdir -p "$HOME/.cache/plasma-rdp-build-tmp"
chmod 700 "$HOME/.cache/plasma-rdp-build-tmp"
export TMPDIR="$HOME/.cache/plasma-rdp-build-tmp"
export LANG=C.UTF-8

python3 scripts/prepare.py --output build/alt-sources

PLASMA_RDP_INSTALL_PAM_CONFIGURATION=OFF \
PLASMA_RDP_LIBEXECDIR=libexec \
PLASMA_RDP_SESSION_COMMAND=/etc/X11/Xsession \
JOBS=4 bash scripts/build-kde.sh "$PWD/build/alt-sources"

bash scripts/check-regressions.sh "$PWD/build/alt-sources"
bash scripts/stage-kde.sh "$PWD/build/alt-sources" "$PWD/build/alt-stage"
```

Для ВМ с небольшим объёмом памяти уменьшите `JOBS` до 2.
`prepare.py` и `stage-kde.sh` требуют нового каталога назначения.
Если подготовка уже была выполнена успешно, не запускайте её повторно:
после установки недостающих пакетов можно повторить только команду сборки.
Для независимой попытки замените `alt-sources` и `alt-stage` во всех командах
на новые имена. Не удаляйте свою старую попытку ради повторного запуска.

Успешный результат — четыре прошедшие регрессионные проверки и файлы
в `build/alt-stage/opt/`. Пока они находятся в staging, системный менеджер
входа и пользовательские сеансы не изменены.

Параметр PAM оставляет штатные правила ALT/TCB, `libexec` соответствует
пакетному `/usr/libexec/plasmalogin-helper`. Debian-профиль PAM для ALT
использовать нельзя.

## 4. Установка на отдельную тестовую ВМ

Перед применением runtime сохраните снимок ВМ: установщик изменяет менеджер
входа и перезапускает его. Не применяйте его к рабочему сеансу, который нужно сохранить.

```sh
sudo apt-get install plasma-login-manager plasma-workspace plasma-desktop krdp \
    pipewire wireplumber plasma6-libkscreen-utils plasma6-integration \
    nftables openssl acl kate konsole
sudo useradd -m -s /bin/bash native-a
sudo useradd -m -s /bin/bash native-b
sudo passwd native-a
sudo passwd native-b
```

Если пользователи уже существуют, повторять `useradd` не нужно.
Это текущая явная лабораторная пара: runtime маршрутизирует именно
`native-a` и `native-b`. Само появление другого пользователя в greeter
не настраивает для него RDP backend.

```sh
sudo modprobe vgem
printf 'vgem\n' | sudo tee /etc/modules-load.d/plasma-rdp-lab.conf >/dev/null
sudo groupadd -f plasma-rdp-render
for u in plasmalogin native-a native-b; do
    sudo usermod -aG plasma-rdp-render "$u"
done
sudo install -m 0644 runtime/fedora/99-plasma-rdp-udmabuf.rules \
    runtime/altlinux/99-plasma-rdp-vgem.rules /etc/udev/rules.d/
sudo udevadm control --reload-rules
sudo udevadm trigger --action=add --subsystem-match=drm
sudo udevadm trigger --action=add /sys/class/misc/udmabuf
sudo udevadm settle
sudo systemctl --global enable pipewire.socket wireplumber.service
```

На проверенной UTM с ядром 6.18.67 понадобился дополнительный обход
выбора устройства, описанный далее. Его устанавливают **до** применения
runtime. Если ваша проверка показывает корректный выбор VGEM и живую
картинку, этот необязательный обход не нужен.

Затем:

```sh
sudo cp -a build/alt-stage/opt/. /opt/
sudo bash runtime/install-handover.sh --apply-to-disposable-vm
sudo reboot
```

Проверка после загрузки:

```sh
systemctl is-active plasmalogin plasma-rdp-dispatch plasma-rdp-isolation
loginctl list-sessions
sudo ss -lntp | grep -E ':3389|:3390'
```

До персонального входа должен работать greeter, без автологина личных
пользователей. Frontend слушает **127.0.0.1:3389**, поэтому одного WireGuard
IP гостя для прямого RDP при настройках по умолчанию недостаточно.
Прямой доступ описан ниже. Для SSH-forward на компьютере клиента выполните
(замените пользователя, ключ и адрес на свои):

```sh
ssh -N -o ExitOnForwardFailure=yes -i ~/.ssh/YOUR_KEY \
    -L 127.0.0.1:13394:127.0.0.1:3389 YOUR_ADMIN@VM_WIREGUARD_IP
```

В Windows App адрес — `127.0.0.1:13394`, транспортный пользователь — `greeter`.
Транспортный пароль можно посмотреть в SSH-терминале ВМ:

```sh
sudo cat /var/lib/plasmalogin/.local/state/plasma-rdp/password
sudo openssl x509 -in /var/lib/plasmalogin/.local/state/plasma-rdp/cert.pem \
    -noout -fingerprint -sha256
```

Не отправляйте пароль или приватный ключ в отчёты. После транспортного
входа выберите `native-a` или `native-b` в Plasma Login Manager и введите
персональный пароль. Встроенный транспортный сертификат самоподписанный.
Backend-порты не открывайте в LAN/WireGuard: маршрутизацию выполняет frontend.

### Прямой доступ по WireGuard, в том числе из Guacamole

Вместо SSH-forward можно привязать frontend к конкретному IPv4-адресу
WireGuard-интерфейса ВМ. Этот адрес должен быть назначен **самой ВМ**.
В актуальном dispatcher доступны параметры `PLASMA_RDP_LISTEN_ADDRESS`
и `PLASMA_RDP_PORT`; значения по умолчанию — `127.0.0.1` и `3389`.
Изменение требует установки актуального `runtime/dispatcher.py`
как `/usr/local/libexec/plasma-rdp-dispatcher`.

```sh
sudo install -m755 runtime/dispatcher.py /usr/local/libexec/plasma-rdp-dispatcher
sudo systemctl edit plasma-rdp-dispatch.service
```

В override укажите свой адрес вместо примерного `10.77.0.10`:

```ini
[Unit]
Wants=network-online.target
After=network-online.target

[Service]
Environment=PLASMA_RDP_LISTEN_ADDRESS=10.77.0.10
Environment=PLASMA_RDP_PORT=3389
RestartSec=5
```

```sh
sudo systemctl daemon-reload
sudo systemctl restart plasma-rdp-dispatch
sudo ss -lntp | grep ':3389'
```

Перезапуск dispatcher разрывает текущие RDP-транспорты, сохраняя личные
сеансы Plasma. На старте ВМ адрес должен появиться до запуска dispatcher;
при позднем появлении интерфейса служба повторит запуск через 5 секунд.
Backend-порты по-прежнему слушают loopback. Не заменяйте их адреса на
WireGuard/LAN и не отключайте `plasma-rdp-isolation`.

В Guacamole задайте протокол RDP, hostname = WireGuard IP ВМ, port = 3389,
username = `greeter`, password = транспортный пароль, security mode = NLA,
domain оставьте пустым. Персональный пароль вводится затем в PLM.
Сеть **сервера guacd**, а не только компьютера с браузером, должна иметь
маршрут к WireGuard IP ВМ. KRdp отправляет LoadBalanceInfo без нового
имени сервера: после личного входа клиент возвращается на тот же адрес/порт.

Сертификат стенда самоподписанный. Для обычной проверки сертификата настройте
доверие на стороне guacd и подходящее имя/SAN. В отдельном лабораторном
подключении Guacamole альтернативой является `Ignore server certificate`;
это отключает проверку сертификата только для данного подключения.
Прямой RDP negotiation по WireGuard проверен 13 декабря 2026;
полный вход через Guacamole на этой ВМ этим сетевым тестом не подтверждается.

## Обход выбора VirtIO вместо VGEM на UTM

13 декабря 2026 года в ALT Regular ARM64: KWin 6.7.6, libdrm 2.4.134,
ядро 6.18.67. VGEM присутствовал и `CREATE_DUMB` от имени greeter проходил,
но `drmGetDevices2` перечислял PCI VirtIO перед faux VGEM.
[Virtual backend KWin 6.7.6](https://github.com/KDE/kwin/blob/v6.7.6/src/backends/virtual/virtual_backend.cpp)
возвращает первое успешно открытое устройство; особая обработка VGEM
внутри цикла не даёт ему приоритет перед предыдущим PCI устройством.
KWin открывал VirtIO render-node и повторял `DRM_IOCTL_MODE_CREATE_DUMB failed`.
Номер card0/card1 менялся после перезагрузки и не является надёжным критерием.

В проект добавлена небольшая временная библиотека
[`prefer-vgem.c`](../runtime/altlinux/prefer-vgem.c). Она сохраняет результат
libdrm, перемещая найденный VGEM в начало массива. Поддерживаются platform
и faux; права устройств и пакетные библиотеки не меняются. Её нужно загружать
только в выделенных headless KWin units. Не используйте `/etc/ld.so.preload`
и не задавайте LD_PRELOAD глобально для рабочего стола.

Сборка обычным пользователем и установка библиотеки под владельцем root:

```sh
mkdir -p build
cc -Wall -Wextra -Werror -fPIC -shared runtime/altlinux/prefer-vgem.c \
    $(pkg-config --cflags libdrm) -ldl -o build/libprefer-vgem.so
sudo install -Dm755 build/libprefer-vgem.so /opt/plasma-rdp-compat/libprefer-vgem.so
sudo install -Dm644 runtime/altlinux/prefer-vgem.conf \
    /etc/systemd/user/plasma-login-kwin_wayland.service.d/prefer-vgem.conf
for u in native-a native-b; do
    home_dir=$(getent passwd "$u" | cut -d: -f6)
    sudo install -D -o "$u" -g "$(id -gn "$u")" -m644 \
        runtime/altlinux/prefer-vgem.conf \
        "$home_dir/.config/systemd/user/plasma-kwin_wayland.service.d/prefer-vgem.conf"
done
```

После применения runtime/перезагрузки проверьте `/proc/PID_KWIN/fd` и
`/sys/class/drm/cardN/device`: KWin должен открыть первичный узел **VGEM**.
`python3 tests/drm-dumb-buffer.py /dev/dri/cardN` должен проходить от имени
пользователя сеанса. Исчезновение ошибок в журнале не заменяет проверку
изображения RDP. Для удаления обхода удалите только созданные
`prefer-vgem.conf` и перезапустите соответствующие сеансы; затем можно
удалить `/opt/plasma-rdp-compat/libprefer-vgem.so`.

Это обход пакетного KWin, а не исправление upstream KWin. Принудительный
`KWIN_COMPOSE=Q` в этой ВМ не дал пригодной RDP-картинки и не применяется.

## Повторная проверка 13 декабря 2026

В пользовательской ALT Regular UTM ARM64 подготовлена новая чистая копия
коммита `041b675` с этим списком зависимостей. Первоначальная попытка
останавливалась на отсутствующих KF6 Config/ConfigWidgets/Crash/DBusAddons/
GuiAddons/StatusNotifierItem; также отсутствовали devel FreeRDP и KPipeWire.
После установки списка APT добавил 74 пакета, без обновлений и удалений.
Сборка всех компонентов и staging завершились; все четыре регрессионных
проверки прошли с FreeRDP 3.34.1, Qt 6.11.3 и Frameworks 6.32.0.

После настройки runtime обнаружен и обойдён выбор VirtIO, описанный выше.
В Windows App подтверждены экран PLM, личный PAM/TCB-вход `native-a`,
переключение в отдельный Wayland-сеанс и изображение Kate/Konsole с
обновляющимся выводом. PAM-файлы совпали с сохранёнными до установки.
Два сеанса, reconnect, изменение разрешения и длительная нагрузка
в этом повторном прогоне пока не подтверждены. Старые результаты матрицы
не переносятся автоматически на новую комбинацию ядра и пакетов.
