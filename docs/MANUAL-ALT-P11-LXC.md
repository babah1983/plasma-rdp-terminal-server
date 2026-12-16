# Ручной стенд: ALT p11 → непривилегированный LXC → два Plasma RDP

Это самостоятельный маршрут установки **в новый пустой контейнер**. Цель —
получить один RDP-адрес, два отдельных рабочих стола Plasma Wayland, вход
по Linux-паролю и возврат к приложениям после обрыва. PLM не устанавливаем
как диспетчер входа. Guacamole размещаем в этом же CT, отдельная база данных
не нужна. Все действия установки ниже выполняются вручную; сборочные скрипты
только готовят исходники, компилируют и создают staging.

Профиль экспериментальный, для отдельной лаборатории. Проверенная платформа —
**ALT PVE 9.1-alt, x86_64, ZFS**, стандартная карта UID/GID непривилегированного
CT `0 → 100000`, 65536 идентификаторов. На Debian PVE с enforcing AppArmor
эта инструкция пока не проверена. Не отключайте защиту хоста для её повторения.

[Протокол повторения на чистом контейнере](MANUAL-ALT-P11-LXC-TEST-20261216.md):
сборка из публичного commit, холодный старт, два пользователя, три обрыва.
Исправление H.264 и [повторная проверка двух сеансов](H264-SOURCE-STOP-20261216.md)
включены в закреплённую ниже версию исходников.
Также проверен прямой Windows App: [настройка сертификатов, клиента и результаты](WINDOWS-APP-LXC-20261216.md).
Ниже Guacamole остаётся первым клиентом для пошаговой приёмки.

## 0. Что приготовить

- Root-доступ к своему PVE и свободный CTID; остальные гости не изменяются.
- Минимум 2 CPU, 4 ГиБ RAM, 1 ГиБ swap и 32 ГиБ диска для CT со сборочной средой.
- Мост с DHCP, DNS и доступом в Интернет; браузер должен видеть IP контейнера.
- На хосте нужны `bash`, `curl`, `sha256sum`, `pct`, `pvesm`, `modprobe`.
- Выделенные тестовые учётки. Не используйте пароли от рабочих систем.

Приняты три контекста: **HOST** — root в bash хоста PVE, **CT ROOT** — root
внутри контейнера, **BUILDER** — обычный пользователь `builder` внутри CT.
При смене контекста открывайте новую указанную оболочку. Значения переменных
не переносятся между оболочками автоматически.

Исходники закреплены на коммите
`3639b9d2f3a29f71844aee7ab7fa0846bfe7d4b0`, пакеты — на архиве p11
**2026-12-15**. Не подменяйте их свежим `main`, Sisyphus или текущим p11 во время
первого повторения. Для обновлений потребуется отдельная проверка совместимости.

Можно создать CT двумя способами: [через pct create](#2а-host-создать-ct-командой)
или [через web UI PVE](#2б-создать-ct-через-web-ui-pve).
В обоих случаях сначала выполните раздел 1 и проверку архива в начале раздела 2.
После создания пути сходятся в [проверке первого запуска](#2в-host-проверить-rootfs-и-выполнить-первый-запуск).

## 1. HOST: проверить ресурсы и выбрать устройства

Запустите `bash` на PVE. Выберите свои значения; **20011 — пример, не резерв**:

```bash
set -e
CTID=20011
STORE=Digma1
BRIDGE=vmbr0
LAB=/var/lib/vz/kde-rdp-manual

pct list
qm list
pvesm status
free -m
test ! -e /etc/pve/lxc/$CTID.conf
test ! -e /etc/pve/qemu-server/$CTID.conf
install -d -m700 "$LAB"
```

Если CTID занят, выберите другой. `STORE` должен существовать и иметь запас места.
В этом профиле используем ZFS storage типа `zfspool`. При другой ФС особенности
корневого владельца и путь к rootfs нужно проверять отдельно.

```bash
modprobe vgem
ls -l /dev/dri /dev/udmabuf
for node in /sys/class/drm/card* /sys/class/drm/renderD*; do
    test -e "$node/device/driver" || continue
    printf '%s\n  device: %s\n  driver: %s\n' "$node" \
        "$(readlink -f "$node/device")" "$(readlink -f "$node/device/driver")"
done
```

Нужны primary **и render-node одного VGEM**, а также `/dev/udmabuf`.
Имена зависят от хоста! На нашем ALT PVE VGEM — `card0`/`renderD129`, драйвер
`/sys/bus/faux/drivers/faux_driver`; физическая amdgpu — `card1`/`renderD128`.
Сверяйте `readlink -f /sys/class/drm/ИМЯ/device`: оба VGEM-узла относятся
к `/sys/devices/faux/vgem` на проверенном ядре, не PCI GPU. При отсутствии VGEM/udmabuf
остановитесь и проверьте поддержку ядра хоста.

**Выбирайте по sysfs, а не по номеру `cardN` или одному слову `faux`.**
На нашем хосте проверка даёт:

| Узел в `/dev/dri` | `device` в sysfs | `device/driver` в sysfs | Выбор для этого стенда |
| --- | --- | --- | --- |
| `card0` | `/sys/devices/faux/vgem` | `/sys/bus/faux/drivers/faux_driver` | Да, primary VGEM |
| `renderD129` | `/sys/devices/faux/vgem` | `/sys/bus/faux/drivers/faux_driver` | Да, render-node того же VGEM |
| `card1` | `/sys/devices/pci0000:00/0000:00:08.1/0000:08:00.0` | `/sys/bus/pci/drivers/amdgpu` | Нет, физическая видеокарта |
| `renderD128` | `/sys/devices/pci0000:00/0000:00:08.1/0000:08:00.0` | `/sys/bus/pci/drivers/amdgpu` | Нет, render-node физической видеокарты |

`faux` — шина программного устройства, `vgem` в пути — нужное устройство.
Primary и render-node должны вести к **одному и тому же VGEM device**.
Путь с `pci…` и драйвером `amdgpu` в этом примере относится к физической AMD GPU.
Номера узлов на другом хосте или после перезагрузки могут отличаться.

После сверки задайте **свои** узлы:

```bash
VGEM_CARD=/dev/dri/card0
VGEM_RENDER=/dev/dri/renderD129
test -c "$VGEM_CARD"
test -c "$VGEM_RENDER"
test -c /dev/udmabuf
```

Не передавайте весь `/dev/dri`, не меняйте глобальные права устройств.
Это доступ к выбранным интерфейсам общего ядра, а не изоляция уровня ВМ.
После перезагрузки **хоста** снова проверьте загрузку VGEM и номера узлов до
старта CT. Здесь CT имеет `onboot=0`; устойчивые имена/порядок загрузки устройств
для автоматического старта всего хоста отдельно не настраиваются.

## 2. HOST: получить rootfs и создать CT

Официальный [каталог BaseALT](https://download.basealt.ru/pub/distributions/ALTLinux/images/p11/cloud/x86_64/).
Нужен **systemd**, не minimal/sysvinit/другой дистрибутив.

```bash
cd "$LAB"
curl --fail --location --output alt-p11-rootfs-systemd-x86_64.tar.xz \
  https://download.basealt.ru/pub/distributions/ALTLinux/images/p11/cloud/x86_64/alt-p11-rootfs-systemd-x86_64.tar.xz
echo '16c918a28806c64fd75b7b06ac4e930d24d900bc4ab478461630f9917f7ed0ad  alt-p11-rootfs-systemd-x86_64.tar.xz' | sha256sum -c -
```

Ожидается `OK`. URL может со временем указывать на новый образ: при несовпадении
**не продолжайте с отключённой проверкой**. Нужны прежний сохранённый архив или
обновлённая и заново проверенная инструкция. Здесь проверен SHA-256 по HTTPS;
проверка подписи издателя GPG не заявляется. Сохраните исходный архив для повторения.

### 2А. HOST: создать CT командой

Выберите **либо 2А, либо 2Б**. После успешного `pct create` переходите сразу к 2В;
повторно создавать контейнер через мастер не нужно.

```bash
pct create "$CTID" "$LAB/alt-p11-rootfs-systemd-x86_64.tar.xz" \
  --hostname kde-rdp-manual --ostype altlinux \
  --unprivileged 1 --features nesting=1 \
  --cores 2 --cpulimit 2 --cpuunits 50 --memory 4096 --swap 1024 \
  --rootfs "$STORE:32" --onboot 0 \
  --net0 "name=eth0,bridge=$BRIDGE,ip=dhcp,type=veth,firewall=1" \
  --dev0 "path=$VGEM_CARD,uid=0,gid=450,mode=0660" \
  --dev1 path=/dev/udmabuf,uid=0,gid=450,mode=0660 \
  --dev2 "path=$VGEM_RENDER,uid=0,gid=450,mode=0660"
pct config "$CTID"
```

Ожидается `unprivileged: 1`, только три выбранных `devN`, без `unconfined`.
Включён только nesting; privileged/keyctl/fuse/mknod не требуются.

### 2Б. Создать CT через web UI PVE

Этот вариант заменяет **только команду pct create из 2А**. Устройства VGEM и
проверенный systemd-архив из предыдущих шагов нужны и здесь. Вкладка General мастера создания
просмотрена в web UI нашего ALT PVE; вся цепочка установки ранее проверялась с
созданием через CLI. Отдельный полный проход установки через GUI пока не выполнен.

#### Положить проверенный rootfs в хранилище шаблонов

У хранилища шаблонов и диска контейнера разные роли. На нашем PVE **local**
поддерживает `Container template`, а **Digma1** — диски CT. ZFS storage Digma1
не нужно превращать в хранилище архивов.

В **AltSRV → Shell** запустите `bash`. Если это новая вкладка Shell, восстановите
переменные раздела 1; здесь и далее **20011 — пример**, используйте выбранный
свободный CT ID, который затем введёте в мастере:

```bash
set -e
CTID=20011
STORE=Digma1
BRIDGE=vmbr0
LAB=/var/lib/vz/kde-rdp-manual
TEMPLATE_STORE=local
TEMPLATE_NAME=alt-p11-rootfs-systemd-x86_64.tar.xz

pct list
qm list
pvesm status --content vztmpl
test ! -e /etc/pve/lxc/$CTID.conf
test ! -e /etc/pve/qemu-server/$CTID.conf
cd "$LAB"
echo '16c918a28806c64fd75b7b06ac4e930d24d900bc4ab478461630f9917f7ed0ad  alt-p11-rootfs-systemd-x86_64.tar.xz' | sha256sum -c -
TEMPLATE_PATH=$(pvesm path "$TEMPLATE_STORE:vztmpl/$TEMPLATE_NAME")
printf 'Template destination: %s\n' "$TEMPLATE_PATH"
```

Должно быть `OK`; для `local` нашего хоста путь —
`/var/lib/vz/template/cache/alt-p11-rootfs-systemd-x86_64.tar.xz`.
Если файл назначения уже существует, сначала проверьте его хеш. При другом
содержимом остановитесь: не перезаписывайте чужой шаблон тем же именем.
Следующий блок копирует только при отсутствии файла:

```bash
if test -e "$TEMPLATE_PATH"; then
    echo "16c918a28806c64fd75b7b06ac4e930d24d900bc4ab478461630f9917f7ed0ad  $TEMPLATE_PATH" | sha256sum -c -
else
    install -m644 "$LAB/$TEMPLATE_NAME" "$TEMPLATE_PATH"
    echo "16c918a28806c64fd75b7b06ac4e930d24d900bc4ab478461630f9917f7ed0ad  $TEMPLATE_PATH" | sha256sum -c -
fi
```

`TEMPLATE_STORE` должен быть активным хранилищем с поддержкой `vztmpl`, каталог
назначения должен существовать. Для другого хоста выберите подходящее хранилище
из вывода `pvesm status --content vztmpl`.

Альтернатива при скачанном архиве на своём компьютере: **local (AltSRV) →
CT Templates → Upload**, выбрать этот `.tar.xz`. После загрузки всё равно
проверьте SHA-256 файла на хосте по команде выше. Далее в мастере выбирается
один и тот же проверенный архив, независимо от способа его переноса.

#### Пройти Create CT

Откройте **Create CT** в верхней панели PVE. Английские подписи ниже соответствуют
просмотренному интерфейсу; при другой локализации ориентируйтесь на смысл поля.

| Вкладка | Что указать |
| --- | --- |
| General | Node: `AltSRV`; CT ID: выбранный свободный номер, например `20011`; Hostname: `kde-rdp-manual` |
| General | **Unprivileged container: включено**, **Nesting: включено**, Add to HA: выключено |
| General | Задайте свой тестовый root-пароль и подтверждение; SSH public key(s) — при необходимости свой публичный ключ |
| Template | Storage: `local`; Template: `alt-p11-rootfs-systemd-x86_64.tar.xz` |
| Disks | Storage: `Digma1`; Disk size: `32` GiB |
| CPU | Cores: `2`; лимит CPU и CPU units будут явно заданы после создания |
| Memory | Memory: `4096` MiB; Swap: `1024` MiB |
| Network | Name: `eth0`; Bridge: `vmbr0`; IPv4: DHCP; Firewall: включён; VLAN tag — пусто, если мост не требует VLAN |
| DNS | Настройки узла, если они доступны из CT; иначе свой доступный DNS-сервер |
| Confirm | Сверьте параметры; **Start after created: выключено**; затем Finish |

Пароль вводите самостоятельно; закрытый SSH-ключ в PVE не загружается.
После Finish дождитесь **Task viewer → Status: OK**. Контейнер должен быть
**stopped**. Не запускайте его до следующих двух этапов. Если случайно включили
автоматический запуск, остановите **только свой новый CT** перед донастройкой.

#### HOST: донастроить остановленный CT

Вернитесь в **AltSRV → Shell → bash**. Переменные не разделяются между вкладками:
снова задайте **тот же CT ID, который только что создали**, и свои узлы VGEM,
проверенные в разделе 1. Здесь прежний `test ! -e ...conf` уже **не выполняется**:
контейнер теперь существует.

```bash
set -e
CTID=20011
STORE=Digma1
BRIDGE=vmbr0
LAB=/var/lib/vz/kde-rdp-manual

pct config "$CTID"
pct status "$CTID"
test "$(pct status "$CTID")" = 'status: stopped'
pct config "$CTID" | grep -qx 'unprivileged: 1'
modprobe vgem
ls -l /dev/dri /dev/udmabuf
```

Перед продолжением сверьте CT ID, hostname, rootfs/storage и сеть в выводе.
Если `unprivileged: 1` отсутствует — не преобразуйте случайно выбранный контейнер:
проверьте параметры созданного нового CT. Снова определите VGEM по sysfs, как
в разделе 1; номера `card0/renderD129` ниже — пример нашего хоста, а не универсальные
имена. Нельзя вместо них передавать физический GPU или весь `/dev/dri`.

```bash
VGEM_CARD=/dev/dri/card0
VGEM_RENDER=/dev/dri/renderD129
test -c "$VGEM_CARD"
test -c "$VGEM_RENDER"
test -c /dev/udmabuf
readlink -f "/sys/class/drm/$(basename "$VGEM_CARD")/device"
readlink -f "/sys/class/drm/$(basename "$VGEM_RENDER")/device"
```

Оба пути должны относиться к VGEM (`/sys/devices/faux/vgem` на проверенном ядре).
Далее выберите **один** способ добавления устройств: командой ниже или через
диалог web UI из следующего подраздела. В обоих случаях остаются обязательными
проверки rootfs и первого запуска из 2В.

##### Вариант 1: параметры и устройства через Shell

Задайте параметры, эквивалентные варианту 2А:

```bash
pct set "$CTID" --ostype altlinux --features nesting=1 \
  --cores 2 --cpulimit 2 --cpuunits 50 --memory 4096 --swap 1024 --onboot 0 \
  --dev0 "path=$VGEM_CARD,uid=0,gid=450,mode=0660" \
  --dev1 path=/dev/udmabuf,uid=0,gid=450,mode=0660 \
  --dev2 "path=$VGEM_RENDER,uid=0,gid=450,mode=0660"
pct config "$CTID"
```

Это команды **хоста**, не Console внутри CT. В просмотренном ALT PVE `ostype`
поддерживает `altlinux`; на обычном Debian PVE такой выбор может отсутствовать —
не подменяйте платформу или тип ОС в этом рецепте без отдельной проверки.

##### Вариант 2: устройства через Resources → Add → Device Passthrough

Выполните в **HOST Shell** только оставшуюся донастройку, без `--devN`:

```bash
pct set "$CTID" --ostype altlinux --features nesting=1 \
  --cores 2 --cpulimit 2 --cpuunits 50 --memory 4096 --swap 1024 --onboot 0
```

Ресурсы выше — профиль примера. Если сознательно выбрали больше RAM/CPU при
создании CT, согласуйте значения с этим выбором перед выполнением команды.

В web UI откройте **свой остановленный CT → Resources → Add → Device
Passthrough**. В диалоге **Add: Device** включите **Advanced**. Добавьте три
устройства по одному, каждый раз явно заполняя все поля:

| Device Path | UID in CT | GID in CT | Access Mode in CT | Read only |
| --- | --- | --- | --- | --- |
| `/dev/dri/card0` — свой проверенный primary VGEM | `0` | **`450`** | `0660` | Выключено |
| `/dev/udmabuf` | `0` | **`450`** | `0660` | Выключено |
| `/dev/dri/renderD129` — свой проверенный render-node VGEM | `0` | **`450`** | `0660` | Выключено |

**Не оставляйте GID in CT со значением по умолчанию `0`: нужно `450` для
каждого из трёх устройств.** Эта группа будет создана внутри CT ниже как
`plasma-rdp-render`. Здесь вводятся идентификаторы **внутри контейнера**,
не GID группы хоста и не смещённые значения `100000`/`100450`.
Это служебная группа нашего стенда: через неё пользовательские RDP-сеансы
получают доступ к VGEM и `/dev/udmabuf`. **450 — выбранный нами номер, а не
стандартный GID KDE или ALT Linux.** Группу создают от root **внутри CT**
командой `groupadd -g450 plasma-rdp-render` в разделе 7; на хосте PVE создавать
её не требуется. До этого шага PVE может назначить устройствам числовой GID 450,
даже если имени группы внутри CT ещё нет.
`0660` даёт чтение и запись владельцу и группе; Read only должен быть выключен.
Если в разделе 5 обнаружится, что GID 450 уже занят, используйте согласованный
свободный GID и здесь, и при создании группы.

После заполнения нажмите **Add**; повторите для остальных устройств. Для уже
добавленного узла выберите строку **Device (devN) → Edit**, исправьте поля и
нажмите **OK**. Если строка уже существует, второй раз её не добавляйте.
Пути `card0/renderD129` в таблице — пример нашего хоста: обязательно сверьте
их с sysfs по разделу 1 перед нажатием Add.

Порядок добавления определяет номера `dev0/dev1/dev2`, но не работу устройств:
`dev1=renderD129, dev2=udmabuf` так же допустимо, как обратный порядок в CLI.
Нужны ровно три выбранных устройства с правильными правами. Не добавляйте
`card1`/`renderD128` из примера: это физическая amdgpu, а не VGEM.

Параметры `path`, `uid`, `gid`, `mode` соответствуют опциям `dev[n]` в
[справке PVE pct.conf](https://github.com/proxmox/pve-docs/blob/master/generated/pct.conf.5-opts.adoc).
Поля диалога сверены со снимками ALT PVE; полный проход установки через GUI
пока остаётся отдельной проверкой.

##### Проверка после любого из двух вариантов

В **HOST Shell** выполните `pct config "$CTID"`.
Проверьте в итоговом конфиге:

- `unprivileged: 1`, `features: nesting=1`, `ostype: altlinux`, `onboot: 0`;
- `cores: 2`, `cpulimit: 2`, `cpuunits: 50`, `memory: 4096`, `swap: 1024`;
- `rootfs` на выбранном ZFS storage, `size=32G`;
- `net0`: `name=eth0`, нужный bridge, `ip=dhcp`, `firewall=1`;
- только три нужных `dev0/dev1/dev2`, с `uid=0,gid=450,mode=0660`.

Если Disks или Network заполнены иначе — исправьте их в **Resources / Network**
этого остановленного нового CT. `pct set` выше не меняет диск или сетевой адрес.
Переходите к **2В**, а после успешной проверки первого запуска — к **разделу 3**.
Блок `pct create` из 2А при этом полностью пропускается.

### 2В. HOST: проверить rootfs и выполнить первый запуск

Этот этап общий для обоих способов создания. В HOST должны быть заданы `CTID`
и `LAB`; CT должен быть остановлен. Сначала ещё раз проверьте:

```bash
pct config "$CTID"
test "$(pct status "$CTID")" = 'status: stopped'
```

**Особенность ALT PVE 9.1-alt/ZFS.** PVE переносит владельца staging-каталога
на rootfs при старте. Для этого **остановленного нового CT со стандартной картой**
проверьте реальный путь и задайте владельца только двум корневым каталогам:

```bash
ROOTVOL=$(pct config "$CTID" | sed -n 's/^rootfs: \([^,]*\).*/\1/p')
ROOTPATH=$(pvesm path "$ROOTVOL")
printf 'CT=%s volume=%s path=%s\n' "$CTID" "$ROOTVOL" "$ROOTPATH"
stat -c '%u:%g %n' "/var/lib/lxc/$CTID/rootfs" "$ROOTPATH"
chown 100000:100000 "/var/lib/lxc/$CTID/rootfs" "$ROOTPATH"
pct start "$CTID"
# В SSH-сеансе HOST убрать переменные инициализации shell перед pct exec.
unset ENV BASH_ENV
pct exec "$CTID" -- stat -c '%u:%g' /
pct exec "$CTID" -- cat /proc/self/uid_map
```

Ожидается `/` **0:0 внутри CT**, карта `0 100000 65536`.
Нет `chown -R`. Если предварительно делали `pct mount`, выполните `pct unmount`
**до chown**: размонтирование снова меняет staging-владельца. При иной карте
UID/GID эти числа не подходят. При `65534:65534` не начинайте установку:
остановите только свой CT, исправьте два каталога и повторите старт.

#### Если pct exec из SSH выдаёт Insecure $ENV{ENV}

Контейнер может успешно запуститься, но следующие команды `pct exec` из
SSH-сеанса **хоста PVE** вместо вывода завершаются сообщением:

```text
Insecure $ENV{ENV} while running with -T switch at /usr/share/perl5/PVE/CLI/pct.pm line 246.
```

Это блокировка запуска дочернего процесса проверкой безопасности Perl из-за
унаследованной переменной `ENV`; аналогичная проверка касается `BASH_ENV`.
Номер строки зависит от версии PVE. На проверенном ALT PVE ошибка воспроизведена
для `pct exec` с заданной `ENV`; после очистки `ENV/BASH_ENV` вызов проходит.
Она сама по себе не означает ошибку запуска CT или неверную карту UID.

В **той же HOST Shell, откуда выполняете pct**, запустите:

```bash
unset ENV BASH_ENV
pct exec "$CTID" -- stat -c '%u:%g' /
pct exec "$CTID" -- cat /proc/self/uid_map
```

`unset` действует только в текущем shell и для его последующих дочерних
процессов, не меняет настройки контейнера или системные файлы. После открытия
нового SSH-сеанса очистка может снова понадобиться. Альтернатива без изменения
окружения текущего shell — убрать переменные только для конкретного вызова:

```bash
env -u ENV -u BASH_ENV pct exec "$CTID" -- stat -c '%u:%g' /
env -u ENV -u BASH_ENV pct exec "$CTID" -- cat /proc/self/uid_map
```

Если эти две проверки уже выполнены **внутри CT** от root через Console или
SSH самого контейнера, результаты равнозначны:

```bash
stat -c '%u:%g' /
cat /proc/self/uid_map
```

Ожидаются соответственно `0:0` и строка `0 100000 65536` (пробелы могут
отличаться). При этих результатах проверка завершена, переходите к разделу 3;
перезапускать CT или повторять `chown` из-за сообщения об `ENV` не нужно.
Не отключайте `-T` и не редактируйте `pct.pm`. Механизм описан в
[справке Perl по безопасности](https://perldoc.perl.org/perlsec#Cleaning-Up-Your-Path).

## 3. CT ROOT: сеть и закреплённые репозитории

В HOST:

```bash
pct enter "$CTID"
bash
```

Дальше внутри CT:

```bash
set -e
systemctl start systemd-networkd-wait-online.service
ip -4 -brief address
getent hosts ftp.altlinux.org
install -d -m700 /root/kde-lxc-tmp
export TMPDIR=/root/kde-lxc-tmp
```

Должен появиться IP на `eth0`, а не только `lo`. `TMPDIR` обязателен до первого
APT: в этом rootfs иначе alternatives может попытаться писать в отсутствующий
`/tmp/.private/root`. После нового root shell снова экспортируйте его.

Только в **новом CT** замените активные источники на датированный архив.
Первый доступ — HTTP с ключом подписи p11: CA bundle октябрьского rootfs не
доверял текущему HTTPS зеркала при проверке. Параметры AllowUnauthenticated
или отключение проверки TLS не используются.

```bash
mkdir /root/apt-before-manual
cp -a /etc/apt/sources.list /etc/apt/sources.list.d /root/apt-before-manual/
find /etc/apt/sources.list.d -name '*.list' -exec mv '{}' '{}.disabled' \;
cat > /etc/apt/sources.list <<'APT'
rpm [p11] http://ftp.altlinux.org/pub/distributions/archive/p11/date/2026/12/15 x86_64 classic
rpm [p11] http://ftp.altlinux.org/pub/distributions/archive/p11/date/2026/12/15 noarch classic
APT
apt-get update
apt-get install -y git ca-certificates
sed -i 's@http://ftp.altlinux.org/@https://ftp.altlinux.org/@' /etc/apt/sources.list
apt-get update
useradd -m -s /bin/bash builder
su - builder
```

В полных версиях пакетов может встретиться `sisyphus+...`: это происхождение
сборки, включённой в p11, а не дополнительный активный репозиторий. В этом CT
активны только две строки датированного архива p11.

## 4. BUILDER: получить точную версию проекта

```bash
git clone https://github.com/babah1983/plasma-rdp-terminal-server.git
cd plasma-rdp-terminal-server
git checkout 3639b9d2f3a29f71844aee7ab7fa0846bfe7d4b0
git rev-parse HEAD
exit
```

Состояние detached HEAD здесь нормально. `exit` возвращает в CT ROOT.

## 5. CT ROOT: установить зависимости

```bash
export TMPDIR=/root/kde-lxc-tmp
cd /home/builder/plasma-rdp-terminal-server
apt-get install -y $(cat scripts/alt-build-deps.txt) \
  plasma-workspace plasma-desktop kde6-runtime pipewire wireplumber \
  plasma6-libkscreen-utils plasma6-integration openssl acl kate konsole nano \
  plasma6-libksysguard-devel kf6-knotifications-devel libcairo-devel \
  autoconf automake libtool libssl-devel libjpeg-devel libpng-devel libuuid-devel \
  guacd libguac-client-rdp guacamole-client tomcat java-17-openjdk-headless
apt-get check
rpm -q plasma-workspace kwin qt6-base-common libfreerdp3 guacd guacamole-client
getent group 450 || true
```

В этой чистой системе GID 450 должен быть свободен. Если занят другой группой,
не переименовывайте её: выберите свободный GID и согласованно поменяйте три
`devN` в **остановленном своём CT** и `groupadd` ниже.
`kde6-runtime` обязателен: он добавляет Breeze, imageformats, Qt Wayland-плагины
и другие desktop-компоненты. Без него первый вход дал чёрный фон и неполный
интерфейс. `plasma6-integration` нужен для Qt Quick/KDE-диалогов;
одних devel-пакетов мало. Устанавливайте runtime **до первого входа**.
`freerdp3`/`xfreerdp3` из списка нужны и для CMake-импортов WinPR.

Не запускайте графический display manager. Для этого чистого профиля:

```bash
systemctl set-default multi-user.target
systemctl disable --now prefdm.service
systemctl mask --now prefdm.service upower.service sys-kernel-debug.mount sys-kernel-config.mount
systemctl stop guacd tomcat
su - builder
```

UPower в CT без батареи не нужен этому desktop-сценарию. Его D-Bus-активация
в проверенном LXC давала задержку и ошибку PrivateUsers. Polkit остаётся штатным;
общих правил «разрешить всё» и прав sudo для desktop-пользователей нет.
ALT использует `prefdm` как wrapper диспетчера входа: одного отключения alias
`display-manager` оказалось недостаточно. Debugfs/configfs внутри этого CT
не нужны; вместо выдачи дополнительных привилегий отключены только их mount units.

## 6. BUILDER: собрать и проверить

```bash
cd ~/plasma-rdp-terminal-server
install -d -m700 "$HOME/.cache/plasma-rdp-build-tmp"
export TMPDIR="$HOME/.cache/plasma-rdp-build-tmp"
export LANG=C.UTF-8
python3 scripts/prepare.py --output build/direct-sources
PLASMA_RDP_DIRECT_SESSION=1 JOBS=2 \
  bash scripts/build-kde.sh "$PWD/build/direct-sources"
bash scripts/check-regressions.sh "$PWD/build/direct-sources"
PLASMA_RDP_DIRECT_SESSION=1 \
  bash scripts/stage-kde.sh "$PWD/build/direct-sources" "$PWD/build/direct-stage"
bash scripts/build-broker.sh
python3 tests/broker-routing.py
c++ -std=c++17 -O2 -Wall -Wextra -Ibuild/direct-sources/krdp-6.7.4/src \
  tests/broker-peer-uid.cpp -o build/broker/broker-peer-uid
bash scripts/build-alt-memory-notifier.sh
c++ -std=c++17 tests/alt-memory-snapshot.cpp -o build/tests/alt-memory-snapshot
build/tests/alt-memory-snapshot
JOBS=2 bash scripts/build-guacamole.sh "$PWD/build/direct-sources" "$PWD/build/guacamole-stage"
exit
```

Не игнорируйте ошибку этапа и не переходите к установке. `prepare.py` сверяет
исходники и применяет патчи, `build-kde.sh` собирает KRdp/KPipeWire без PLM,
`stage-kde.sh` складывает runtime в `build/direct-stage`. `build-guacamole.sh`
собирает daemon, libguac и RDP-plugin в `build/guacamole-stage`, без установки
в живую систему. Регрессии проверяют
реальный Progressive codec, время жизни объектов, потоки и координаты ввода.
В codec-тесте ожидается отрицательная проверка старого пути; весь скрипт
при успешном прогоне завершается с кодом 0. Сборочные каталоги должны быть новыми.
Повторять `build-kde.sh` после устранения ошибки можно в том же дереве;
`prepare.py` и `stage-kde.sh` требуют нового выходного каталога.

## 7. CT ROOT: установить runtime и брокер

В этом разделе создаётся **`plasma-rdp-render` — служебная группа внутри
контейнера**, которой принадлежат три переданных устройства: primary VGEM,
render-node того же VGEM и `/dev/udmabuf`. Режим `0660` разрешает чтение и запись
root и участникам этой группы, обеспечивая доступ пользовательским RDP-сеансам.
Настройка устройств в PVE задаёт числового владельца, а `groupadd` ниже создаёт
соответствующую группу в системе контейнера; **на хосте PVE её создавать не нужно**.

GID **450 выбран для этого стенда**, не зарезервирован KDE/ALT Linux.
Проверка его доступности выполнена в разделе 5. Если выбран другой свободный
GID, замените `450` в `groupadd` ниже и в настройках **всех трёх** устройств PVE.
Имя группы `plasma-rdp-render` сохраните: его использует конфигурация проекта.
При регистрации RDP-пользователей далее скрипт `plasma-rdp-enroll-user` добавит
их в эту группу командой `usermod -aG`; вручную добавлять всех пользователей
контейнера в неё не требуется.
Если повторяете установку и группа уже существует, проверьте
`getent group plasma-rdp-render`: при совпадающем GID повторно создавать её не нужно.

```bash
set -e
cd /home/builder/plasma-rdp-terminal-server
build/broker/broker-peer-uid
cp -a --no-preserve=ownership build/direct-stage/opt/. /opt/
cp -a --no-preserve=ownership build/guacamole-stage/opt/. /opt/
groupadd -g450 plasma-rdp-render
install -Dm755 runtime/lxc/start-direct-session.sh /usr/local/libexec/plasma-rdp-direct-session
install -Dm755 runtime/lxc/start-direct-server.sh /usr/local/libexec/plasma-rdp-direct-server
install -Dm644 runtime/lxc/plasma-rdp-direct.service /etc/systemd/user/plasma-rdp-direct.service
install -Dm644 runtime/lxc/plasma-rdp-session@.service /etc/systemd/system/plasma-rdp-session@.service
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
install -m755 runtime/broker/issue-session-certificate.sh /usr/local/libexec/plasma-rdp-issue-session-certificate
install -m644 runtime/user-kwin.conf /usr/local/share/plasma-rdp-broker/user-kwin.conf
install -m644 runtime/broker/plasma-rdp-auth.service /etc/systemd/system/
install -m644 runtime/broker/plasma-rdp-broker.service /etc/systemd/system/
```

Исправление уведомления памяти ALT ставится **до запуска рабочих столов**:

```bash
test "$(rpm -q --qf '%{VERSION}-%{RELEASE}' plasma-workspace)" = 6.7.6-alt1
install -d -m700 /root/plasma-rdp-before
cp -a /usr/lib64/qt6/plugins/kf6/kded/freememorynotifier.so /root/plasma-rdp-before/
install -m755 build/alt-memory-notifier/build/bin/freememorynotifier.so \
  /usr/lib64/qt6/plugins/kf6/kded/freememorynotifier.so
```

Уведомления не выключаем: модуль получает MemTotal/MemAvailable из согласованного
представления `/proc/meminfo` контейнера. RPM-обновление может заменить файл;
для другой Plasma сначала нужна сверка исходников и повторная сборка.

## 8. CT ROOT: адрес, сертификат, два Linux-пользователя

Укажите **IP своего CT из шага 3**, закрепите DHCP lease на DHCP-сервере, если
адрес может меняться. Пример ниже обязательно заменить:

**Перед выполнением блока замените `RDP_ADDRESS=192.168.1.73` на реальный IP
своего контейнера**, например `RDP_ADDRESS=192.168.1.111`. Адрес `.73` — только
пример, не обязательный адрес стенда. В этом профиле один и тот же IP используется:

- для прослушивания брокера: `PLASMA_RDP_LISTEN_ADDRESS` в
  `/etc/systemd/system/plasma-rdp-broker.service.d/listen.conf`;
- в `subjectAltName` сертификата frontend и при выпуске пользовательских
  сертификатов командами `plasma-rdp-issue-session-certificate`;
- в обоих полях `hostname` подключений Guacamole из раздела 9 и в адресе
  подключения Windows App.

Для привязки брокера этот IP должен быть назначен сетевому интерфейсу CT.
Команды ниже подставляют `$RDP_ADDRESS` в файлы при выполнении: последующее
изменение переменной **не обновляет** уже записанный `listen.conf` или сертификаты.
Если блок уже выполнен с чужим IP, исправьте `listen.conf`, перевыпустите
сертификаты для своего IP и обновите клиентские подключения; после изменения
systemd-конфигурации нужны `systemctl daemon-reload` и перезапуск брокера.
При замене issuer клиентам потребуется заново проверить доверие к сертификату.

```bash
RDP_ADDRESS=192.168.1.73
install -d -m700 /etc/plasma-rdp-broker
umask 077
openssl req -x509 -newkey rsa:2048 -nodes -days 7 \
  -subj /CN=plasma-rdp-manual-lab -addext "subjectAltName=IP:$RDP_ADDRESS" \
  -addext "basicConstraints=critical,CA:TRUE,pathlen:0" \
  -keyout /etc/plasma-rdp-broker/key.pem -out /etc/plasma-rdp-broker/cert.pem
chmod 600 /etc/plasma-rdp-broker/*.pem
install -d /etc/systemd/system/plasma-rdp-broker.service.d
cat > /etc/systemd/system/plasma-rdp-broker.service.d/listen.conf <<CONFIG
[Service]
Environment=PLASMA_RDP_LISTEN_ADDRESS=$RDP_ADDRESS
CONFIG
useradd -m -s /bin/bash plasma-a
useradd -m -s /bin/bash plasma-b
passwd plasma-a
passwd plasma-b
/usr/local/libexec/plasma-rdp-enroll-user plasma-a plasma-b
/usr/local/libexec/plasma-rdp-issue-session-certificate plasma-a "$RDP_ADDRESS"
/usr/local/libexec/plasma-rdp-issue-session-certificate plasma-b "$RDP_ADDRESS"
systemctl daemon-reload
systemctl enable plasma-rdp-broker.service
```

Пароли вводятся интерактивно, не в командной строке. Не добавляйте пользователей
в shadow/auth/wheel и не выдавайте ACL к `/etc/tcb`. Root frontend проверяет PAM,
backend получает одноразовый UID-bound секрет. У каждого backend свой закрытый
ключ; ключ frontend в home не копируется. Сертификаты пользователей содержат
внешний IP и подписаны сертификатом лабораторного frontend, который в этом
семидневном профиле также служит issuer. Это не промышленная схема PKI.
Листовые сертификаты действуют до 6 дней, короче issuer; перед истечением
их нужно перевыпустить. При смене issuer клиент заново проверяет доверие.
При неверном IP или истекающем issuer helper останавливается с ошибкой.

**Не выполняйте** `enable plasma-rdp-session@plasma-a` или `@plasma-b`:
рабочие столы запускаются брокером после успешного входа, не при загрузке.

## 9. CT ROOT: собственный Guacamole

Этот небольшой стенд использует штатный web-client ALT 1.5.5 и свою сборку guacd 1.6.0.
На отдельном CT они не меняют существующий Guacamole вашей инфраструктуры.
В сборку уже входят исправления обновления внешнего буфера, переноса GDI в
`PostConnect` и обработки ошибки транспорта. [Происхождение backports Apache](GUACAMOLE-FREERDP33.md). Штатный guacd p11 с FreeRDP 3.33.1 аварийно завершался в
`gdi_init()` ещё до PAM-входа: прежний вызов из `PreConnect` слишком ранний.
Отдельная установка и `LD_PRELOAD` адаптера здесь не нужны.

```bash
cd /home/builder/plasma-rdp-terminal-server
env LD_LIBRARY_PATH=/opt/plasma-rdp-guacamole/lib /opt/plasma-rdp-guacamole/sbin/guacd -v
systemctl disable --now guacd.service
systemctl mask guacd.service
install -Dm644 runtime/lxc/plasma-rdp-guacd.service /etc/systemd/system/plasma-rdp-guacd.service
cat > /etc/guacamole/guacamole.properties <<'PROPERTIES'
guacd-hostname: 127.0.0.1
guacd-port: 4822
user-mapping: /etc/guacamole/user-mapping.xml
PROPERTIES
chown root:tomcat /etc/guacamole/guacamole.properties
chmod 640 /etc/guacamole/guacamole.properties
```

**В обоих полях `hostname` ниже замените `192.168.1.73` на тот же IP своего CT,
который указали в `RDP_ADDRESS` в разделе 8**, например `192.168.1.111`.
XML не подставляет переменную shell `$RDP_ADDRESS`: впишите сам IP явно.
Он должен совпадать с адресом прослушивания брокера и адресом в сертификатах.

Создайте `/etc/guacamole/user-mapping.xml` своим редактором. Вставьте ниже,
замените `CHOOSE_WEB_PASSWORD`, `LINUX_PASSWORD_A`, `LINUX_PASSWORD_B`, сохраните
файл. Первый — **отдельный пароль входа в web-интерфейс**, остальные — пароли,
заданные через `passwd` на шаге 8. Два профиля доступны одному владельцу стенда.
В этом лабораторном TLS/PAM-профиле пароли тестовых RDP-учёток явно заданы
в XML; вход в web-интерфейс использует отдельный пароль владельца стенда.

```bash
nano /etc/guacamole/user-mapping.xml
```

В `nano` сохранение: `Ctrl+O`, Enter; выход: `Ctrl+X`.

```xml
<user-mapping>
  <authorize username="lab" password="CHOOSE_WEB_PASSWORD">
    <connection name="Plasma A">
      <protocol>rdp</protocol>
      <param name="hostname">192.168.1.73</param>
      <param name="port">3389</param>
      <param name="username">plasma-a</param>
      <param name="password">LINUX_PASSWORD_A</param>
      <param name="security">tls</param>
      <param name="ignore-cert">true</param>
      <param name="resize-method">display-update</param>
      <param name="connection-timeout">60000</param>
    </connection>
    <connection name="Plasma B">
      <protocol>rdp</protocol>
      <param name="hostname">192.168.1.73</param>
      <param name="port">3389</param>
      <param name="username">plasma-b</param>
      <param name="password">LINUX_PASSWORD_B</param>
      <param name="security">tls</param>
      <param name="ignore-cert">true</param>
      <param name="resize-method">display-update</param>
      <param name="connection-timeout">60000</param>
    </connection>
  </authorize>
</user-mapping>
```

Замените оба hostname на свой IP. Все пароли в XML должны быть корректно XML-экранированы
(`&amp;`, `&lt;`, `&quot;` для `&`, `<`, `"`); для первой пробы можно сгенерировать
длинные случайные пароли из букв и цифр. Файл с plaintext паролями доступен
только root и Tomcat. Это простой локальный лабораторный способ, не схема
управления пользователями для провайдера.

```bash
chown root:tomcat /etc/guacamole/user-mapping.xml
chmod 640 /etc/guacamole/user-mapping.xml
systemctl daemon-reload
systemctl enable plasma-rdp-guacd tomcat
```

APT может дополнительно установить новую Java как поставщика `java-headless`.
Для воспроизводимого запуска Tomcat выберите явно установленную Java 17 и
ограничьте heap. В этом LXC Java оценивала максимальный heap как 15,55 ГиБ
при лимите CT 4 ГиБ: она видела память хоста. Для двух web-сеансов здесь задаём
64–512 МиБ heap, сохраняя остальные штатные JAVA_OPTS:

```bash
test -x /usr/lib/jvm/jre-17-openjdk/bin/java
cp -a /etc/tomcat/tomcat.conf /root/plasma-rdp-before/tomcat.conf
sed -i 's@^JAVA_HOME=.*@JAVA_HOME="/usr/lib/jvm/jre-17-openjdk"@' /etc/tomcat/tomcat.conf
sed -i 's@^JAVA_OPTS="@JAVA_OPTS="-Xms64m -Xmx512m @' /etc/tomcat/tomcat.conf
```

`ignore-cert=true` ограничен этими двумя профилями с тестовыми семидневными
самоподписанными сертификатами. Для эксплуатации нужна проверяемая PKI для
frontend и backend. Helper выше выпускает только краткоживущие лабораторные
сертификаты; управление промышленной PKI, отзывом и автоматическим продлением
в этом рецепте не реализовано.
HTTP web-интерфейс используйте только в изолированной LAN/VPN, без публикации
в Интернет. Для внешнего доступа необходим HTTPS/reverse proxy.

## 10. HOST: холодный старт без автологина

Выйдите из CT ROOT (`exit` из bash, затем из `pct enter`) и в прежнем HOST bash:

```bash
pct shutdown "$CTID" --timeout 60
pct start "$CTID"
pct exec "$CTID" -- systemctl is-system-running --wait
pct exec "$CTID" -- bash -c 'systemctl is-active plasma-rdp-broker plasma-rdp-auth plasma-rdp-guacd tomcat'
pct exec "$CTID" -- loginctl list-sessions
pct exec "$CTID" -- ss -ltnp
```

`pct start` возвращает управление раньше завершения загрузки; `--wait` ждёт её.
Ожидается `running`, все четыре службы `active`, **No sessions** до первого
RDP-входа. `3389` слушает IP CT, `3390` и `4822` — только `127.0.0.1`;
backend `3391/3392` ещё отсутствуют. Tomcat слушает `8080`.
Графического рабочего стола в консоли PVE здесь не ожидается: он появляется
в RDP-клиенте после входа пользователя.
`pct enter` сам не создаёт графический сеанс, но дополнительные ручные логины
по SSH/console появятся в `loginctl` — отличайте их от Plasma.

При firewall разрешите TCP8080 только от своего браузера, TCP3389 — только от
нужных RDP-клиентов. Не открывайте 3390–3410/4822 в сеть. Для Guacamole внутри
CT нужен доступ к собственному IP:3389. Глобально firewall не выключайте.

## 11. Браузер: проверить два сеанса

Откройте `http://IP_КОНТЕЙНЕРА:8080/guacamole/`, войдите как `lab` с web-паролем.

1. Для отрицательной проверки временно задайте неверный `password` только
   в профиле A в XML. Войдите в web-интерфейс и откройте **Plasma A**:
   подключение должно завершиться ошибкой, а `loginctl` не показать Plasma.
   После ошибки нажмите **Главная**, чтобы остановить автоматические попытки.
   Верните правильный пароль в XML, выйдите из web-интерфейса и войдите снова.
   Подключитесь к **Plasma A**.
2. Дождитесь Plasma, запустите Kate через KRunner (`Alt+Space`, `kate`, Enter).
   На экране приветствия Kate нажмите **New File / Новый файл**, затем наберите
   несохранённый текст `MANUAL-A`. Не выходите из Plasma.
3. Во второй вкладке откройте **Plasma B**, запустите Kate, создайте новый файл
   и наберите `MANUAL-B`. A должен остаться доступным.
4. В каждом сеансе откройте Konsole и выполните `id -un`: имена должны отличаться.
5. Измените размер окна браузера несколько раз в обоих сеансах. В Konsole
   выполните `kscreen-doctor -o`: смотрите `Geometry` и режим со звёздочкой.
   Должен меняться настоящий режим виртуального
   выхода, а не только масштаб картинки.
6. После каждого resize проверьте мышью попадание в меню/кнопки Kate и ввод
   нового текста. В сборке есть [исправление геометрии указателя](INPUT-GEOMETRY.md);
   сохранение картинки само по себе ещё не подтверждает корректный ввод.
7. Для проверки обновления картинки выполните в Konsole
   `while sleep 1; do date -u +%T; done`. Секунды должны обновляться во время
   resize и после переподключений; остановка счётчика — `Ctrl+C`.

Первый запуск Plasma может занять время. При ошибке не переключайте security
на NLA и не открывайте backend-порт: сначала смотрите журналы ниже.

## 12. HOST: обрыв транспорта и возврат к Kate

До обрыва снимите PID, затем закройте **только транспорт** через перезапуск брокера:

```bash
pct exec "$CTID" -- pgrep -a -u plasma-a kate
pct exec "$CTID" -- pgrep -a -u plasma-b kate
pct exec "$CTID" -- systemctl restart plasma-rdp-broker.service
```

Оба клиента отключатся. Нажмите **Reconnect** в Guacamole. После подключения
должны вернуться прежние Kate с текстом; повторные `pgrep` должны показать
те же PID. Допишите `AFTER-RECONNECT-A/B`, проверьте живые секунды и новые размеры.
Повторите 3 раза. Это не перезапуск CT/desktop/KRdp.

Не открывайте несколько активных подключений **к одному Linux-пользователю**:
разные размеры таких клиентов могут чередовать разрешение одного desktop.
Простой reload вкладки иногда оставляет прежнее соединение guacd на время живым.
Для штатного отключения используйте меню Guacamole `Ctrl+Alt+Shift` → Disconnect;
для теста обрыва выше закрываются все транспорты брокера. После подключения
проверьте, что на backend по одному установленному соединению на пользователя.

«Выход» в меню Plasma завершает desktop и приложения. Переподключение после
выхода создаёт новый сеанс. Сохранение приложений при обрыве **не означает**
их сохранение после перезагрузки CT/хоста.

## 12.1. Прямой Windows App

После приёмки Guacamole можно отключить его клиентов и повторить тест через
Windows App: [точные параметры RDP, доверие issuer и протокол](WINDOWS-APP-LXC-20261216.md).

### Создать и импортировать .rdp

На компьютере с Windows App сохраните следующий **обычный текстовый** файл
как `Plasma-A.rdp` (не `.rdp.txt`). **Замените `192.168.1.73` на IP своего CT,
тот же, что в `RDP_ADDRESS` раздела 8 и в подключениях Guacamole.** Для второго
сеанса создайте отдельный `Plasma-B.rdp`, заменив username на `plasma-b`.
Пароли в эти файлы не вписывайте.

```text
full address:s:192.168.1.73:3389
username:s:plasma-a
screen mode id:i:1
desktopwidth:i:1280
desktopheight:i:800
session bpp:i:32
dynamic resolution:i:1
smart sizing:i:1
use multimon:i:0
use redirection server name:i:0
authentication level:i:2
prompt for credentials on client:i:1
prompt for credentials:i:1
enablecredsspsupport:i:0
```

**`enablecredsspsupport:i:0` обязателен для этого проверенного профиля:** он
отключает CredSSP/NLA. Брокер использует TLS и проверяет Linux-пароль через PAM.
Это не отключение TLS или проверки сертификатов. В обычном диалоге Add PC
Windows App для macOS отдельный переключатель CredSSP не представлен, поэтому
используйте **Connections → Import from RDP file** и импортируйте оба файла.

После импорта откройте настройки каждого подключения:

| Поле | Значение |
| --- | --- |
| PC name | IP своего CT и порт `3389`, например `192.168.1.111:3389` |
| User account | Отдельная учётка для каждого профиля: `plasma-a` или `plasma-b` |
| Gateway | **No gateway** |
| Display → Update the session resolution on resize | Включено |
| Display → Use all monitors / Retina | Выключено для начальной проверки |

Существующее подключение с уже заданным `enablecredsspsupport:i:0` также можно
использовать: поменяйте адрес и проверьте выбранную учётку. Одной смены адреса
недостаточно, если в профиле сохранён пароль от прежнего стенда. Для проверки
скрытого параметра экспортируйте профиль и убедитесь, что строка осталась `:0`.

### Какие логин и пароль вводить

Используйте **Linux-учётку внутри CT** из раздела 8:

- для Plasma A: имя ровно `plasma-a`, пароль, заданный `passwd plasma-a`;
- для Plasma B: имя ровно `plasma-b`, пароль, заданный `passwd plasma-b`.

Имя вводится без `DOMAIN\`, `.\` и `@…`; поле домена оставьте пустым.
Это тот же пароль соответствующего Linux-пользователя, который указан в его
RDP-профиле Guacamole. Пароль входа в web-интерфейс Guacamole (`lab`), root-пароль
CT, учётка PVE и Microsoft Account для этой проверки не подходят.
Проверьте раскладку клавиатуры и Caps Lock при задании и вводе пароля.

Если при **Ask when required** вход отклоняется до PAM, попробуйте выбрать
в User account явно заданную учётку с заполненными именем и текущим паролем.
Проверьте, что Windows App не использует старую сохранённую запись. Пароль
вводите через интерфейс клиента, не добавляйте его в `.rdp` или команды Shell.

### Первый вход и отказ подключения

На Mac разрешите Windows App доступ к **Локальной сети**, если macOS запросит
его. При предупреждении о сертификате сначала сверьте SHA-256 с выводом
команды **внутри CT от root**:

```bash
openssl x509 -in /etc/plasma-rdp-broker/cert.pem -noout -fingerprint -sha256
```

После сверки можно добавить доверие именно своему лабораторному issuer.
Backend-сертификат для `127.0.0.1` здесь не подходит: внешний клиент приходит
по IP CT, в том числе после перенаправления. Не копируйте закрытый ключ
frontend пользователям и не отключайте проверку всех сертификатов клиента.

Если Windows App выдаёт `0x7` или Guacamole пишет `Server refused connection`,
одного клиентского сообщения недостаточно для диагноза. В CT ROOT проверьте:

```bash
journalctl -b -u plasma-rdp-auth -u plasma-rdp-broker --no-pager -n100
```

`PAM rejected user=… status=7` означает отказ аутентификации: сначала сверьте
Linux-пароль и выбранного пользователя. `ERRINFO_SERVER_DENIED_CONNECTION`
без сообщений о проверке PAM может означать пустой пароль или отсутствующее/
недопустимое имя пользователя: этот frontend проверяет их до вызова PAM.
Сам код `0x7` не доказывает проблему сертификата или перенаправления.

## 13. Диагностика и границы результата

В CT ROOT:

```bash
systemctl --failed
systemctl status plasma-rdp-broker plasma-rdp-auth plasma-rdp-guacd tomcat --no-pager
journalctl -b -u plasma-rdp-broker -u plasma-rdp-auth --no-pager -n100
journalctl -b -u plasma-rdp-session@plasma-a -u plasma-rdp-session@plasma-b --no-pager -n100
journalctl -b -u plasma-rdp-guacd -u tomcat --no-pager -n100
ss -ltnp
ss -tnp
loginctl list-sessions
id plasma-a
id plasma-b
```

- Чёрный экран: проверьте владельца `/`, три устройства/GID, `plasma6-integration`,
  `/tmp/.X11-unix`, отсутствие display manager и запуск именно `plasma-rdp-guacd`
  с библиотеками из `/opt/plasma-rdp-guacamole/lib`.
- `Connection refused`: адрес CT, DHCP, `systemctl`, firewall, режим **TLS**.
- Low Memory: журнал KDED должен содержать `/proc/meminfo scope`; не выключайте
  уведомления вместо проверки установленного модуля и реального MemAvailable.
- Не публикуйте сырые home, XML-пароли, закрытые ключи, токены и журналы
  аутентификации. Для issue достаточно версий, шага ошибки и очищенного фрагмента.

Это инструкция лабораторного воспроизведения, не релиз для провайдера.
Не проверены массовая нагрузка, MFA/LDAP/смена истёкшего пароля, полноценная PKI,
работа под enforcing AppArmor Debian PVE. В logind остаётся `Remote=no`.
Передача clipboard в прямом PlasmaScreencast backend пока не реализована;
аудио, печать и перенаправление устройств не входят в эту приёмку.
Изменение захвата без restart относится к Progressive/Guacamole; H.264 имеет
другой путь. Часовой тест прежней сборки не является часовым тестом этой установки.

## 14. Остановить или удалить только свой стенд

Сохраните нужные документы. Для паузы в HOST достаточно:

```bash
pct shutdown "$CTID" --timeout 60
```

Автозапуск CT выключен. Для полного удаления сначала ещё раз сверяйте **свой**
CTID/hostname/rootfs через `pct config "$CTID"`, затем:

```bash
pct destroy "$CTID"
```

Это безвозвратно удаляет диск выбранного CT, включая документы/пароли/сборки.
Не выгружайте VGEM и не меняйте устройства хоста: их могут использовать другие CT.
Rootfs-архив и эту закреплённую инструкцию полезно оставить для следующей пробы.
