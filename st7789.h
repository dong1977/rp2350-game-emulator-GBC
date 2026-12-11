#ifndef __ST_7789_H
#define __ST_7789_H
#include <stdio.h>
#include "pico/stdlib.h"
#include "hardware/dma.h"
#include "hardware/gpio.h"  
#include "hardware/pio.h"
#include "hardware/timer.h"
#include "hardware/uart.h"  


#define DISP_HOR_RESOLUTION				240 
#define DISP_VER_RESOLUTION				320
/* LCD color */
#define White          0xFFFF
#define Black          0x0000
#define Grey           0xF7DE
#define Blue           0x001F
#define Blue2          0x051F
#define Red            0xF800
#define Magenta        0xF81F
#define Green          0x07E0
#define Cyan           0x7FFF
#define Yellow         0xFFE0

/* Color values */
#define RGB16(r,g,b) (((r << 8) & 0xF800)|((g << 3) & 0x07E0)|(b >> 3))
#define	C_BLACK		RGB16(0,0,0)
#define	C_BLUE		RGB16(0,0,255)
#define	C_RED		RGB16(255,0,0)
#define	C_MAGENTA	RGB16(255,0,255)
#define	C_GREEN		RGB16(0,255,0)
#define	C_CYAN		RGB16(0,255,255)
#define	C_YELLOW	RGB16(255,255,0)
#define	C_WHITE		RGB16(255,255,255)
#define	C_LGRAY		RGB16(160,160,160)
#define	C_GRAY		RGB16(128,128,128)

// Định nghĩa một số mã lệnh chuẩn của ST7789
#define ST7789_SWRESET 0x01
#define ST7789_SLPOUT  0x11
#define ST7789_NORON   0x13
#define ST7789_INVOFF  0x20
#define ST7789_INVON   0x21
#define ST7789_DISPON  0x29
#define ST7789_MADCTL  0x36
#define ST7789_COLMOD  0x3A


#define TFT_PARALLEL_8_BIT
#define TFT_WIDTH  160
#define TFT_HEIGHT 144
#define FRAME_BUFFER_SIZE (TFT_WIDTH * TFT_HEIGHT) // 2 byte (16-bit) cho mỗi pixel

#define TFT_CS   9
#define TFT_DC  10
#define TFT_RST 13
#define TFT_WR  11
#define TFT_RD  18

#define TFT_D0   0  // Tự động hiểu D1=GP1, D2=GP2... D7=GP7

struct priv_t
{
    /* Con trỏ trỏ tới phân vùng bộ nhớ chứa toàn bộ file ROM game (.gb / .gbc) */
    uint8_t *rom;

    /* Con trỏ trỏ tới phân vùng bộ nhớ RAM mở rộng của băng để lưu tiến trình (Save file) */
    uint8_t cart_ram[32*1024];

    /* Ma trận đệm hai chiều (Framebuffer) lưu trữ hình ảnh gốc 160x144 của Game Boy */
    uint16_t fb[2][FRAME_BUFFER_SIZE] __attribute__((aligned(4)));
    uint8_t current_buffer;
};
void tft_gpio_init();
void st7789_set_window(uint16_t x0, uint16_t y0, uint16_t x1, uint16_t y1);
void st7789_set_window_pio(uint16_t x0, uint16_t y0, uint16_t x1, uint16_t y1);
void st7789_clear_screen(uint16_t color); 
void st7789_init();
void st7789_fillRect(int16_t x, int16_t y, int16_t w, int16_t h, uint16_t color);
void GUI_Text(uint16_t Xpos, uint16_t Ypos, uint8_t *str,uint16_t Color, uint16_t bkColor);
void tft_pio_dma_init();
void tft_pio_read_init(PIO pio, uint sm, uint offset, uint data_pin_base, uint rd_pin) ;
void tft_pio_write_dma_init(PIO pio, uint sm, uint offset, uint data_pin_base, uint wr_pin);
void tft_read_register(PIO pio_w, uint sm_w, PIO pio_r, uint sm_r, 
                       uint data_pin_base, uint8_t cmd, 
                       uint8_t *result_buffer, uint32_t bytes_to_read) ;
void switch_to_read_mode(PIO pio_w, uint sm_w, PIO pio_r, uint sm_r, uint data_base) ;                       
void switch_to_write_mode(PIO pio_w, uint sm_w, PIO pio_r, uint sm_r, uint data_base) ;

void tft_update_screen_pio_dma_nonblocking(); 
void tft_update_screen_pio_dma_pure_async_with_ptr(uint16_t* buffer, uint32_t buffer_size);
void tft_update_screen_pio_dma();
void tft_fill_frame_buffer(uint16_t color_16bit);
void tft_load_image_to_frame_buffer(const uint8_t *img_ptr, uint16_t img_w, uint16_t img_h, uint16_t dst_x, uint16_t dst_y) ;
void tft_display_image_dma(const uint8_t *img_ptr, uint16_t x, uint16_t y, uint16_t w, uint16_t h);
void __PutChar(unsigned short Xpos,unsigned short Ypos,unsigned char c,unsigned short charColor,unsigned short bkColor);
void __GUI_Text(uint16_t Xpos, uint16_t Ypos, uint8_t *str,uint16_t Color, uint16_t bkColor);
void st7789_fillRect_pio(int16_t x, int16_t y, int16_t w, int16_t h, uint16_t color);
#endif