# Huong dan APU va am thanh I2S

Tai lieu nay mo ta phan APU/I2S trong project Game Boy chay tren Raspberry Pi
Pico 2 (RP2350).

## Thanh phan

- `gb_audio.c` va `gb_audio.h`: mo phong cac thanh ghi APU Game Boy, tao mau
  am thanh va cung cap API cho emulator.
- `gb_audio_i2s.pio`: chuong trinh PIO phat du lieu I2S.
- DMA va PIO cua Pico SDK: chuyen cac mau stereo tu bo dem ra chan I2S.
- `walnut_cgb.h`: emulator goi `audio_read()` va `audio_write()` khi truy cap
  thanh ghi am thanh.

APU trong project duoc tich hop truc tiep vao `gb_audio.c`; khong can cai them
mot thu vien audio ben thu ba de build. CMake can Pico SDK va cac module
hardware DMA, IRQ, PIO, timer, GPIO, sync va clock.

## Yeu cau

- Raspberry Pi Pico 2 / RP2350.
- Raspberry Pi Pico SDK phu hop voi project (CMakeLists.txt hien dat SDK 2.2.0).
- CMake, Ninja va GNU Arm Embedded Toolchain.
- DAC I2S hoac module khuech dai co dau vao I2S. Khong noi loa truc tiep vao
  chan GPIO.

## Build tren Windows

Mo PowerShell tai thu muc project. Neu Pico SDK chua duoc tu dong tim thay,
dat `PICO_SDK_PATH` den thu muc SDK:

```powershell
$env:PICO_SDK_PATH = "C:\duong-dan\toi\pico-sdk"
```

Tao va build firmware:

```powershell
cmake -S . -B build -G Ninja -DPICO_BOARD=pico2
cmake --build build
```

Neu da co thu muc `build` duoc cau hinh truoc do, co the chi can chay lenh
`cmake --build build`. File firmware de nap thuong nam tai
`build\gameboy_cgb.uf2`.

De nap, dua Pico 2 vao che do BOOTSEL, ket noi USB va sao chep file UF2 vao
o dia RP2350 hien ra.

## Ket noi I2S

Chan duoc dat trong `gb_audio.c`:

| Tin hieu | GPIO |
| --- | ---: |
| DATA | 28 |
| BCLK | 26 |
| LRCLK / WS | 27 |

Ket noi GND chung giua Pico 2 va DAC. Kiem tra so do chan cua module DAC va
cau hinh I2S cua module truoc khi cap nguon; cac module co the dat ten chan
khac nhau. Tan so lay mau cua firmware la 32768 Hz, stereo, moi mau gom hai
kenh 16-bit. Neu DAC khong ho tro dinh dang/clock nay, can dieu chinh PIO va
cau hinh mau cho phu hop.

## Tich hop vao emulator

`main.c` goi cac ham theo thu tu moi frame:

```c
gb_audio_init();        // Goi mot lan luc khoi dong
gb_audio_begin_frame(); // Truoc khi chay mot frame Game Boy
gb_run_frame_dualfetch(&gb_context);
gb_audio_submit_frame(); // Sau khi chay xong frame
```

Emulator doc/ghi thanh ghi qua `audio_read(addr)` va `audio_write(addr,
value)`. API nay luu cac lan ghi trong frame va ap dung lai theo thoi diem
tuong doi khi tao mau. Hay goi `gb_audio_begin_frame()` va
`gb_audio_submit_frame()` dung mot lan cho moi frame de giu dong bo am thanh.

`gb_audio_set_volume(percent)` dat muc am luong tong trong khoang 0–100.
`gb_audio_get_stats()` doc so lan audio underrun, buffer drop va APU event
drop; cac bo dem nay huu ich khi chan doan dut quang hoac nhieu do qua tai.
`gb_audio_play_sine_test(frequency_hz, duration_ms)` phat tone kiem tra de
tach loi duong I2S/DAC khoi loi tao am APU.

## Chan doan khong co tieng / tieng nhieu

1. Chay sine test (tam thoi bo comment vi du trong `main.c`). Neu tone van
   nhieu, kiem tra pin DATA/BCLK/LRCLK, GND, DAC, nguon va dinh dang I2S truoc.
2. Neu sine sach nhung game co tieng u, kiem tra luong ghi thanh ghi APU va
   thu tu goi hai ham `gb_audio_begin_frame()` / `gb_audio_submit_frame()`.
3. Theo doi cac chi so underrun, buffer drop va APU event drop; gia tri tang
   lien tuc co the chi ra emulator khong tao mau kip hoac qua nhieu lan ghi APU.
4. Thu giam am luong bang `gb_audio_set_volume()` va kiem tra nguon/bo khuech
   dai rieng, day tin hieu ngan va noi mass chac chan.

## Tai lieu va thu vien lien quan

- [APU tham khao trong Gameboy-Enhanced-CardputerAdv](https://github.com/stelios333/Gameboy-Enhanced-CardputerAdv/tree/master/lib/minigb_apu_cardputer)
- [MiniGBS - du an nen duoc minigb_apu trich dan](https://github.com/baines/MiniGBS)
- [Raspberry Pi Pico SDK](https://github.com/raspberrypi/pico-sdk)
- [Pico SDK: huong dan C/C++ chinh thuc](https://www.raspberrypi.com/documentation/microcontrollers/c_sdk.html)
- [Pico examples](https://github.com/raspberrypi/pico-examples)
- [Peanut-GB emulator (nen tang cua Walnut-GB)](https://github.com/deltabeard/Peanut-GB)
- [SameBoy (mot so doan ma duoc ghi chu trong Walnut-CGB)](https://github.com/LIJI32/SameBoy)
- [Tac gia cac phan Walnut-CGB](https://github.com/Mr-PauI)
- [CMake documentation](https://cmake.org/documentation/)

Lien ket APU o tren la ma tham khao cho viec phat trien; firmware hien tai
dung phan APU tich hop trong project va khong tu dong tai hoac lien ket thu
vien CardputerAdv/MiniGBS.
