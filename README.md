# Vibe coded, beware before use

# HID lighting under Wine

The [Beatmania IIDX](https://pages.omaera.org/arcade-linux/konami/iidx/) page lists
**"HID lighting doesn't work"** as a known issue. This page fixes it for HID
controllers whose lights are driven by spice2x through the Windows HID API.

It was tested with:

- a [Pico-Game-Controller `pocket-iidx`](https://github.com/speedypotato/Pico-Game-Controller/tree/release/pocket-iidx)
  running the prebuilt `Pico_Game_Controller.uf2` (USB ID `1ccf:8048`, reported as
  *Konami Amusement beatmania IIDX controller premium model*)
- CachyOS (Arch-based), Wine 11.23 with WoW64, spice2x run as `spice64.exe -cfg` / `spice64.exe`

The steps assume the [Environment setup](https://pages.omaera.org/arcade-linux/konami/iidx/#environment-setup)
of the IIDX page is done, and use its `$WINEPREFIX`, `$GAMEDIR` and `spice64wine.exe` names.
If your spice executable is called something else, use that name instead.

!!! info

    The fix only touches HID devices you list and only the spice executable. Other
    games in the same prefix are unaffected.

## Why it doesn't work

There are three separate problems. All three must be fixed:

1. **Wine hides the light outputs.** Wine's `winebus` exposes anything that looks like a
   gamepad or joystick through SDL, which only carries inputs. Output reports (lights)
   are only reachable when the device goes through the `hidraw` backend, and Wine only
   does that for a short built-in list of devices.
2. **Wine's `hid.dll` doesn't fill in the report ID.** spice2x builds a zeroed report and
   fills it with `HidP_SetUsageValue` / `HidP_SetButtons`. On Windows these functions also
   write the report ID into the first byte. Wine leaves it at `0`, so the write is rejected
   (`ERROR_INVALID_PARAMETER`) and nothing ever reaches the controller.
3. **The controller shows up a few seconds late.** `winebus` enumerates `hidraw` devices
   asynchronously after `wineserver` starts. If spice starts first, it doesn't find the
   controller, and the bindings show as *device missing*.

??? note "How to confirm each problem yourself"

    - `WINEDEBUG=trace+hid wine ...` prints `ignoring non-hidraw device 1ccf:8048` while
      problem 1 is present, and `creating hidraw device 1ccf:8048` once it's fixed.
    - Writing to the device directly from Linux proves the controller and kernel work.
      This turns every light on for a moment. Use the report ID and size of your own device:

        ```sh
        python3 -c "import os; fd=os.open('/dev/hidrawN', os.O_RDWR); os.write(fd, bytes([2]+[0xff]*15))"
        ```

    - Starting Wine from a stopped `wineserver` and listing HID devices straight away
      shows fewer devices than a few seconds later (problem 3).

## Pre-requisites

In addition to the IIDX page's pre-requisites, you need `clang`, `lld` and `llvm` to build
a small DLL:

=== "Arch Linux"

    ```sh
    sudo pacman -S clang lld llvm
    ```

=== "Other distributions"

    Install your distribution's `clang`, `lld` and `llvm` packages. Only Arch-based systems
    were tested.

You also need your controller's USB vendor and product ID:

```sh
lsusb
# Bus 003 Device 019: ID 1ccf:8048 Konami Amusement beatmania IIDX controller premium model
```

The steps below use `1ccf:8048`. Replace it with your own ID.

## 1. Give your user access to the controller's `hidraw` node

Create `/etc/udev/rules.d/71-controller-hidraw.rules`:

```
SUBSYSTEM=="hidraw", KERNEL=="hidraw*", ATTRS{idVendor}=="1ccf", ATTRS{idProduct}=="8048", MODE="0660", TAG+="uaccess"
```

Then reload the rules and replug the controller:

```sh
sudo udevadm control --reload
sudo udevadm trigger
```

!!! warning

    Keep the number below `73`. The `uaccess` tag only takes effect if the rule runs
    before `73-seat-late.rules`.

Check that your user can read and write the node:

```sh
for h in /sys/class/hidraw/*; do grep -q 1CCF:00008048 $h/device/uevent && ls -l /dev/$(basename $h); done
getfacl /dev/hidrawN   # should list user:<you>:rw-
```

## 2. Make Wine use `hidraw` for the controller

Use uppercase hex, in the form `VID:PID`:

```sh
wine reg add 'HKLM\System\CurrentControlSet\Services\WineBus' /v EnableHidraw /t REG_MULTI_SZ /d '1CCF:8048' /f
wineserver -w
```

!!! warning

    Let `wineserver -w` finish instead of killing the server with `wineserver -k`.
    Registry changes are only saved to disk when the server exits normally.

For several devices, add one `VID:PID` per line to the `EnableHidraw` value with `wine regedit`.

From now on, spice2x lists the controller as two devices, one per HID collection:

| Device path contains | What it is |
|---|---|
| `VID_1CCF&PID_8048&COL01` | buttons, turntable |
| `VID_1CCF&PID_8048&COL02` | lights |

Bindings made earlier against the SDL device (a path without `&COL01`) no longer match.
Rebind them in step 5.

## 3. Install the `hid.dll` proxy

This is a tiny 64-bit `hid.dll` that forwards every function to Wine's own `hid.dll`.
The only difference: when `HidP_SetUsageValue`, `HidP_SetUsages` or `HidP_UnsetUsages`
succeeds and the report's first byte is still `0`, it writes the report ID there,
as Windows does.

Create a folder for it, for example `$WINEPREFIX/hidproxy`, and save the two files below in it.

`hidproxy.c`:

```c
/* hid.dll proxy for Wine: forwards everything to hid_wine.dll (a copy of Wine's hid.dll),
 * but makes HidP_SetUsageValue/SetUsages/UnsetUsages fill the report ID into report[0]
 * when it is 0, like Windows does. Wine leaves it 0, so WriteFile fails with
 * ERROR_INVALID_PARAMETER and apps such as spice2x never reach the device. */
typedef long NTSTATUS;
typedef unsigned short USAGE, USHORT;
typedef unsigned long ULONG;
typedef unsigned char UCHAR;
typedef void *HMODULE;
typedef void *PPD; /* PHIDP_PREPARSED_DATA */

#define HIDP_STATUS_SUCCESS 0x00110000L

/* HIDP_BUTTON_CAPS / HIDP_VALUE_CAPS both start with UsagePage (USHORT) then ReportID (UCHAR) */
typedef struct { USHORT UsagePage; UCHAR ReportID; UCHAR rest[69]; } CAPS72;

__declspec(dllimport) HMODULE __stdcall LoadLibraryA(const char *);
__declspec(dllimport) void *__stdcall GetProcAddress(HMODULE, const char *);

typedef NTSTATUS (__stdcall *set_value_fn)(int, USAGE, USHORT, USAGE, ULONG, PPD, char *, ULONG);
typedef NTSTATUS (__stdcall *set_usages_fn)(int, USAGE, USHORT, USAGE *, ULONG *, PPD, char *, ULONG);
typedef NTSTATUS (__stdcall *get_caps_fn)(int, USAGE, USHORT, USAGE, CAPS72 *, USHORT *, PPD);

static HMODULE real;
static void *fn(const char *name)
{
    if (!real) real = LoadLibraryA("hid_wine.dll");
    return real ? GetProcAddress(real, name) : 0;
}

static void fill_report_id(const char *caps_fn, int type, USAGE page, USHORT coll, USAGE usage, PPD pp, char *buf, ULONG len)
{
    CAPS72 caps[16];
    USHORT n = 16;
    get_caps_fn get = (get_caps_fn)fn(caps_fn);
    if (!len || buf[0] || !get) return;
    if (get(type, page, coll, usage, caps, &n, pp) == HIDP_STATUS_SUCCESS && n) buf[0] = (char)caps[0].ReportID;
}

NTSTATUS __stdcall proxy_SetUsageValue(int type, USAGE page, USHORT coll, USAGE usage, ULONG value, PPD pp, char *buf, ULONG len)
{
    set_value_fn f = (set_value_fn)fn("HidP_SetUsageValue");
    NTSTATUS st = f(type, page, coll, usage, value, pp, buf, len);
    if (st == HIDP_STATUS_SUCCESS) fill_report_id("HidP_GetSpecificValueCaps", type, page, coll, usage, pp, buf, len);
    return st;
}

static NTSTATUS set_usages(const char *name, int type, USAGE page, USHORT coll, USAGE *list, ULONG *count, PPD pp, char *buf, ULONG len)
{
    set_usages_fn f = (set_usages_fn)fn(name);
    ULONG requested = *count;
    NTSTATUS st = f(type, page, coll, list, count, pp, buf, len);
    if (st == HIDP_STATUS_SUCCESS && requested) fill_report_id("HidP_GetSpecificButtonCaps", type, page, coll, list[0], pp, buf, len);
    return st;
}

NTSTATUS __stdcall proxy_SetUsages(int type, USAGE page, USHORT coll, USAGE *list, ULONG *count, PPD pp, char *buf, ULONG len)
{
    return set_usages("HidP_SetUsages", type, page, coll, list, count, pp, buf, len);
}

NTSTATUS __stdcall proxy_UnsetUsages(int type, USAGE page, USHORT coll, USAGE *list, ULONG *count, PPD pp, char *buf, ULONG len)
{
    return set_usages("HidP_UnsetUsages", type, page, coll, list, count, pp, buf, len);
}
```

`build.sh`:

```sh
#!/bin/sh
# Builds the hid.dll proxy and installs it next to spice. Re-run after every Wine upgrade.
# Usage: GAMEDIR=/path/to/contents ./build.sh
set -e
: "${GAMEDIR:?set GAMEDIR to your game contents directory}"
cd "$(dirname "$0")"
W=/usr/lib/wine/x86_64-windows   # Wine's 64-bit PE DLLs; adjust if your distro puts them elsewhere
{ echo "LIBRARY hid"; echo "EXPORTS"
  for e in $(llvm-readobj --coff-exports $W/hid.dll | sed -n 's/.*Name: //p'); do
    case $e in
      HidP_SetUsageValue|HidP_SetUsages|HidP_UnsetUsages) echo "  $e=proxy_${e#HidP_}";;
      *) echo "  $e=hid_wine.$e";;
    esac
  done; } > hid.def
clang --target=x86_64-pc-windows-msvc -O2 -fno-stack-protector -fno-builtin -c hidproxy.c -o hidproxy.o
lld-link /nologo /dll /noentry /nodefaultlib /def:hid.def /out:hid.dll hidproxy.o $W/libkernel32.a
cp hid.dll "$GAMEDIR/hid.dll"
cp $W/hid.dll "$GAMEDIR/hid_wine.dll"
echo "installed hid.dll + hid_wine.dll to $GAMEDIR"
```

Build and install:

```sh
cd $WINEPREFIX/hidproxy
chmod +x build.sh
GAMEDIR=$GAMEDIR ./build.sh
```

Then tell Wine to load the native `hid.dll` for spice only:

```sh
wine reg add 'HKCU\Software\Wine\AppDefaults\spice64wine.exe\DllOverrides' /v hid /t REG_SZ /d native,builtin /f
wineserver -w
```

!!! warning "Put the DLLs next to the executable, not in `modules`"

    `WINEDLLPATH` is searched **after** Wine's own DLL directory, so a `hid.dll` in
    `$GAMEDIR/modules` is never used: Wine always finds its own `hid.dll` first. The proxy
    has to sit in `$GAMEDIR`, next to `spice64wine.exe`, together with the override above.

!!! warning "64-bit only"

    The proxy is 64-bit. A 32-bit executable such as a standalone `spicecfg.exe` skips it
    without any error and still has broken lights. Configure with `wine spice64wine.exe -cfg`
    as the IIDX page does.

## 4. Wait for the controller before starting spice

Add one line before the spice command in your launch script. It keeps Wine busy for about
5 seconds, so `winebus` has time to enumerate the controller before spice looks for it:

```sh
#!/bin/sh
export GAMEDIR=(your game contents directory here)
export WINEPREFIX=(your Wine prefix)
export LD_LIBRARY_PATH="$GAMEDIR/modules"
export WINEDLLPATH="$GAMEDIR/modules"
# unset DISPLAY # Try this if you use Wayland and want to experiment

cd $GAMEDIR
# winebus enumerates hidraw devices asynchronously; give it time so the controller isn't "missing"
wine cmd /c "ping -n 6 127.0.0.1 >nul" </dev/null >/dev/null 2>&1

wine spice64wine.exe \
    -iidxsounddevice wasapi \
    -audiobackend pipewire \
    -audiodummy \
    -iidxdisablecams \
    -ea
```

Do the same for the configurator, for example in a `spicecfg.sh`:

```sh
#!/bin/sh
export GAMEDIR=(your game contents directory here)
export WINEPREFIX=(your Wine prefix)
cd $GAMEDIR
wine cmd /c "ping -n 6 127.0.0.1 >nul" </dev/null >/dev/null 2>&1
wine spice64wine.exe -cfg
```

!!! warning

    Don't use `wineserver -p` for this. The server can stay alive indefinitely, and any
    `wineserver -w` afterwards then never returns.

## 5. Bind buttons and lights

Run `spicecfg.sh` (or `wine spice64wine.exe -cfg` after waiting a few seconds).

- **Buttons / Analogs:** bind to the `…&COL01…` device. The turntable is the **X** axis.
- **Lights:** bind to the `…&COL02…` device. Its outputs are named *Instance 1…N*.

For the Pico-Game-Controller `pocket-iidx` firmware, light *Instance N* belongs to switch
*Button N* (the firmware's `LED_GPIO` array follows the same order as `SW_GPIO`), followed
by one RGB zone:

| spice light | Instance | | spice light | Instance |
|---|---|---|---|---|
| P1 1 | 1 | | P1 Start | 9 |
| P1 2 | 2 | | Effect | 10 |
| P1 3 | 3 | | VEFX | 11 |
| P1 4 | 4 | | Turntable P1 R | 13 |
| P1 5 | 5 | | Turntable P1 G | 14 |
| P1 6 | 6 | | Turntable P1 B | 15 |
| P1 7 | 7 | | | |

!!! info

    The prebuilt `pocket-iidx` firmware reports 15 light values (12 buttons + 1 RGB zone),
    while the `WS2812B_LED_ZONES 2` in the repository source would give 18. spice2x may
    still list *Instance 16–18*; they do nothing.
    The firmware falls back to reactive lighting (a button lights up while pressed) when it
    receives no light data for 1 second.

## Troubleshooting

All commands below run in your prefix (`export WINEPREFIX=...`).

| Symptom | Check |
|---|---|
| No `COL02` device / lights show *device missing* | Is the `EnableHidraw` value set (step 2)? Did spice start before the controller showed up (step 4)? |
| Device found, lights never react | `WINEDEBUG=+loaddll wine spice64wine.exe -cfg 2>&1 \| grep -i 'hid.*dll'` must show `$GAMEDIR\HID.DLL ... native` and `hid_wine.dll`. If you see `system32\hid.dll ... builtin`, the override name doesn't match your executable, or it is a 32-bit executable. |
| Lights stopped after a Wine upgrade | Run `build.sh` again. The `hid_wine.dll` copy must come from the installed Wine. |
| Nothing happens even with the proxy | Check the controller itself with the direct `hidraw` write under *How to confirm each problem yourself*. |
