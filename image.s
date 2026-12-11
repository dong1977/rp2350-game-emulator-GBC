/* File: game_rom.s */
.section .rodata          /* Đặt dữ liệu vào vùng bộ nhớ Flash (Read-Only Data) */
.align 4                  /* Căn lề 4-bytes để CPU ARM đọc dữ liệu nhanh nhất */

/* Định nghĩa nhãn toàn cục cho mã C có thể gọi được */
.global mario_rom_start
.global mario_rom_end
.global logo_bin_start
.global logo_bin_end
.global logo2_bin_start
.global logo2_bin_end
.global logo3_bin_start
.global logo3_bin_end

logo_bin_start:
    .incbin "logo1.bin"
logo_bin_end:

logo2_bin_start:
    .incbin "logo2.bin"
logo2_bin_end:

logo3_bin_start:
    .incbin "logo3.bin"
logo3_bin_end:
mario_rom_start:
    //.incbin "tetris.gb"   /* Đường dẫn trực tiếp đến file ROM game của bạn */
    //.incbin "prince.gb"
    //.incbin "mario.gb"
    //.incbin "MarioLandDX.gb"
    //.incbin "game.gbc"
    //.incbin "SuperMarioBros.gbc"
    //.incbin "LegendofZelda.gbc"
    //.incbin "SuperMario.gb"
    //.incbin "Tetris.gbc"
    .incbin "SuperMarioLand6.gb"
mario_rom_end: