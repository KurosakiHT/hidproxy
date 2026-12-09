# Vibe coded, beware before use

# HID lighting for spice2x under Wine

Fixes **"HID lighting doesn't work"** from the [IIDX on Linux guide](https://pages.omaera.org/arcade-linux/konami/iidx/)
for HID controllers whose lights spice2x drives through the Windows HID API.

Tested on a fresh prefix with a [Pico-Game-Controller `pocket-iidx`](https://github.com/speedypotato/Pico-Game-Controller/tree/release/pocket-iidx)
(prebuilt `.uf2`, USB ID `1ccf:8048`), CachyOS, Wine 11.23 (WoW64), 64-bit spice2x.
`$WINEPREFIX`, `$GAMEDIR` and `spice64wine.exe` follow the guide's environment setup.
Replace `1ccf:8048` with your ID from `lsusb`.

## Why it fails

1. `winebus` sends gamepads through SDL, which carries inputs only. Lights need the `hidraw` backend, which Wine enables for only a few built-in devices.
2. Wine's `HidP_SetUsageValue` / `HidP_SetUsages` don't write the report ID into byte 0 as Windows does, so the write fails with `ERROR_INVALID_PARAMETER`.
3. `winebus` finds `hidraw` devices a few seconds after `wineserver` starts. If spice starts first, the controller shows as *device missing*.

## Setup

Needs `clang lld llvm` (`sudo pacman -S clang lld llvm`).

1. **hidraw access.** Create `/etc/udev/rules.d/71-controller-hidraw.rules` (keep the number below 73, or `uaccess` has no effect):

   ```
   SUBSYSTEM=="hidraw", KERNEL=="hidraw*", ATTRS{idVendor}=="1ccf", ATTRS{idProduct}=="8048", MODE="0660", TAG+="uaccess"
   ```

   Then run `sudo udevadm control --reload && sudo udevadm trigger` and replug the controller.

2. **Make Wine use hidraw.** Use uppercase `VID:PID`; for several devices, put one per line with `wine regedit`.

   ```sh
   wine reg add 'HKLM\System\CurrentControlSet\Services\WineBus' /v EnableHidraw /t REG_MULTI_SZ /d '1CCF:8048' /f
   wineserver -w   # not -k: the registry is only saved on a clean exit
   ```

   The controller now shows as `…&COL01…` (buttons, turntable) and `…&COL02…` (lights). Old SDL bindings no longer match.

3. **Install the `hid.dll` proxy.** `hidproxy.c` forwards every call to a copy of Wine's `hid.dll` (`hid_wine.dll`) and only fills in the report ID. Then:

   ```sh
   GAMEDIR=$GAMEDIR ./build.sh   # re-run after every Wine upgrade
   wine reg add 'HKCU\Software\Wine\AppDefaults\spice64wine.exe\DllOverrides' /v hid /t REG_SZ /d native,builtin /f
   wineserver -w
   ```

   - The DLLs must sit next to the exe, not in `modules`: Wine searches `WINEDLLPATH` after its own DLLs.
   - 64-bit only. A 32-bit `spicecfg.exe` skips the proxy without an error, so configure with `wine spice64wine.exe -cfg`.

4. **Wait for the controller.** In both launch scripts (game and `-cfg`), add this before the spice command:

   ```sh
   wine cmd /c "ping -n 6 127.0.0.1 >nul" </dev/null >/dev/null 2>&1
   ```

   Don't use `wineserver -p` for this: a later `wineserver -w` then never returns.

5. **Bind.** Bind buttons and analogs (turntable = X axis) to `COL01`, and lights (*Instance 1…N*) to `COL02`. For `pocket-iidx`:

   | Light | Instance |
   |---|---|
   | P1 1–7 | 1–7 |
   | P1 Start | 9 |
   | Effect / VEFX | 10 / 11 |
   | Turntable P1 R / G / B | 13 / 14 / 15 |

   Instances 16–18, if listed, do nothing. If lights only react to button presses, the firmware is getting no data from the game: that is its fallback after 1 s without data.

## Troubleshooting

| Symptom | Check |
|---|---|
| No `COL02` / *device missing* | Is `EnableHidraw` set (step 2)? Did spice start too early (step 4)? `WINEDEBUG=trace+hid` should print `creating hidraw device 1ccf:8048`. |
| Device found, lights dead | `WINEDEBUG=+loaddll wine spice64wine.exe -cfg 2>&1 \| grep -i 'hid.*dll'` must show `$GAMEDIR\HID.DLL … native` and `hid_wine.dll`. `system32\hid.dll … builtin` means a wrong exe name in the override, or a 32-bit exe. |
| Broke after a Wine upgrade | Re-run `build.sh`. |
| Still nothing | Test the controller from Linux (use your own report ID and size): `python3 -c "import os; fd=os.open('/dev/hidrawN', os.O_RDWR); os.write(fd, bytes([2]+[0xff]*15))"` |

## License

[GPL-3.0](LICENSE)
