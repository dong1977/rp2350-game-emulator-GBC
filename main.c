#include <stdio.h>
#include "pico/stdlib.h"
#include "hardware/dma.h"
#include "hardware/pio.h"
#include "hardware/timer.h"
#include "hardware/uart.h"
#include "hardware/clocks.h"
#include "hardware/vreg.h"
#include <pico/multicore.h>
#include "hardware/sync.h"

#include "st7789.h"
#include "gb_audio.h"
#define ENABLE_LCD 1
#define ENABLE_SOUND 1
//#define PEANUT_GB_HIGH_LCD_ACCURACY 1
#define WALNUT_FULL_GBC_SUPPORT 1
#include "walnut_cgb.h"
#include "tft_parallel.pio.h" // File sinh ra tự động từ CMake
// Bọc thư viện Bootrom vào đây để sửa lỗi liên kết C++
#include <pico/bootrom.h>
//extern uint16_t frame_buffer[FRAME_BUFFER_SIZE];
void core1_main();
struct priv_t priv;

// Data will be copied from src to dst
extern const uint8_t mario_rom_start[];
extern const uint8_t mario_rom_end[];
extern const uint8_t logo_bin_start[];
extern const uint8_t logo2_bin_start[];
extern const uint8_t logo3_bin_start[];


const uint8_t *gb_rom = (uint8_t *)&mario_rom_start[0];

const char src[] = "Hello, world! (from DMA)";
char dst[count_of(src)];

//#include "blink.pio.h"

extern uint32_t isr_count ;
struct gb_s gb_context;

// UART defines
// By default the stdout UART is `uart0`, so we will use the second one
#define UART_ID uart0
#define BAUD_RATE 115200

// Use pins 4 and 5 for UART1
// Pins can be changed, see the GPIO function select table in the datasheet for information on GPIO assignments
#define UART_TX_PIN 16
#define UART_RX_PIN 17
#define  LED 25
#define GB_WIDTH            160
#define GB_HEIGHT           144
#define LCD_SIZE            160
volatile uint8_t frame_ready = 0;
volatile bool core1_ready = false;
void lcd_draw_line(struct gb_s *gb, const uint8_t *pixels, const uint_fast8_t line)
{
    
    uint32_t lcd_line = line;

    uint16_t *fb_line_ptr = (uint16_t *)&(((struct priv_t *)gb->direct.priv)->fb[priv.current_buffer][line * LCD_SIZE]);
    // Tính toán dòng tương ứng trong Framebuffer 128x128 (từ 0 đến 127)

    //uint16_t *fb_line_ptr = (uint16_t *)&framebuffer[lcd_line * LCD_SIZE];

    if (gb->cgb.cgbMode)
    {
        // Chế độ Game Boy Color: Bỏ qua 16 pixel đầu, lấy 128 pixel tiếp theo
        for (uint32_t x = 0; x < 160; x+=2) {
            fb_line_ptr[x+1] = gb->cgb.fixPalette[pixels[x]];
            fb_line_ptr[x] = gb->cgb.fixPalette[pixels[x + 1]];
        }
    }
    else
    {
        // Chế độ Trắng đen (DMG)
        static const uint16_t dmg_palette[] = { 0xFFFF, 0x75AD, 0xAA52, 0x0000 };
        for (uint32_t x = 0; x < 160; x+=2) {
            fb_line_ptr[x+1] = dmg_palette[pixels[x] & 3];
            fb_line_ptr[x] = dmg_palette[pixels[x + 1] & 3];
        }
    }

    if (line == (GB_HEIGHT - 1)) {
        frame_ready = 1;
    }
}
// 1. Hàm đọc 1 byte (8-bit) tiêu chuẩn
uint8_t gb_rom_read(struct gb_s *gb, const uint_fast32_t addr) {
	 // Bóc tách con trỏ cấu trúc priv được lưu trong core giả lập
	    struct priv_t *p = (struct priv_t *)gb->direct.priv;

	    // Đọc 1 byte dữ liệu từ mảng ROM nằm trên SDRAM
	    return p->rom[addr];
    //return priv.rom[addr];
}

// 2. Hàm đọc nhanh 2 byte (16-bit) tối ưu cho đường truyền FMC của STM32
uint16_t gb_rom_read_16bit(struct gb_s *gb, const uint_fast32_t addr) {

	// Lấy con trỏ priv từ cấu trúc hệ thống của Walnut-CGB
	    struct priv_t *p = (struct priv_t *)gb->direct.priv;
	    return (p->rom[addr]) | (p->rom[addr + 1] << 8);
    //return *(uint16_t*)&priv.rom[addr];
}

// 2. Hàm tối ưu nạp kép lệnh 32-bit độc quyền của Walnut-CGB
uint32_t gb_rom_read_32bit(struct gb_s *gb, const uint_fast32_t addr) {
	// Bóc tách con trỏ priv được lưu trong core giả lập
	    struct priv_t *p = (struct priv_t *)gb->direct.priv;

	    // Đọc 4 byte liên tiếp và ghép lại thành uint32_t an toàn
	    return (p->rom[addr])       |
	           (p->rom[addr + 1] << 8)  |
	           (p->rom[addr + 2] << 16) |
	           (p->rom[addr + 3] << 24);
    //return *(uint32_t*)&priv.rom[addr];
}
// 3. Hàm quản lý đọc ghi Save game trực tiếp vào vùng RAM mở rộng
uint8_t gb_cart_ram_read(struct gb_s *gb, const uint_fast32_t addr) {
	 // 1. Bóc tách con trỏ cấu trúc priv được lưu trữ trong core giả lập
	    struct priv_t *p = (struct priv_t *)gb->direct.priv;

	    // 2. Đọc 1 byte dữ liệu từ phân vùng cart_ram nằm trên SDRAM
	    return p->cart_ram[addr];

}
void gb_cart_ram_write(struct gb_s *gb, const uint_fast32_t addr, const uint8_t val) {
	 // 1. Bóc tách con trỏ cấu trúc priv được lưu trữ trong core giả lập
	    struct priv_t *p = (struct priv_t *)gb->direct.priv;

	    // 2. Ghi 1 byte dữ liệu (val) vào phân vùng cart_ram nằm trên SDRAM
	    p->cart_ram[addr] = val;

}
void gb_error(struct gb_s *gb, const enum gb_error_e err, const uint16_t val) {
    // Hàm bắt lỗi hệ thống của bộ giả lập (Tạm thời để trống)
}
// Function to read the BOOTSEL button state
bool get_bootsel_button() {
    // Disable interrupts to prevent flash access corruption
    uint32_t ints = save_and_disable_interrupts();
    
    // Read the button state via the official SDK helper
    bool pressed;
    //pressed = pico_bootsel_via_string();
    
    // Restore interrupts immediately
    restore_interrupts(ints);
    
    return pressed;
}
void GB_Process_Input(void) {

    // Đọc chân nút bấm (Giả sử các chân nút được cấu hình Pull-up, nhấn xuống = 0)
	gb_context.direct.joypad_bits.down   = gpio_get(8);
	gb_context.direct.joypad_bits.left   = gpio_get(14);
	gb_context.direct.joypad_bits.right  = gpio_get(15);
	gb_context.direct.joypad_bits.a      = gpio_get(21);
	gb_context.direct.joypad_bits.b      = gpio_get(22);
	gb_context.direct.joypad_bits.start  = gpio_get(20);
#if 0
    gb_context.direct.joypad_bits.select =gpio_get(12);
    gb_context.direct.joypad_bits.up     = -1;
#else
    gb_context.direct.joypad_bits.select =-1;
    gb_context.direct.joypad_bits.up     = gpio_get(12);
#endif
}
// Hàm kiểm tra xem nút BOOTSEL có đang được nhấn không

void gameboy_gpio_init(void) {
    // Cấu hình các chân GPIO cho nút bấm (Giả sử các chân này là 8, 12, 14, 15, 18, 19, 20)
    gpio_init(8);
    gpio_set_dir(8, GPIO_IN);
    gpio_pull_up(8);

    gpio_init(12);
    gpio_set_dir(12, GPIO_IN);
    gpio_pull_up(12);

    gpio_init(14);
    gpio_set_dir(14, GPIO_IN);
    gpio_pull_up(14);

    gpio_init(15);
    gpio_set_dir(15, GPIO_IN);
    gpio_pull_up(15);

    gpio_init(22);
    gpio_set_dir(22, GPIO_IN);
    gpio_pull_up(22);

    gpio_init(21);
    gpio_set_dir(21, GPIO_IN);
    gpio_pull_up(21);

    gpio_init(20);
    gpio_set_dir(20, GPIO_IN);
    gpio_pull_up(20);
}     
int main(){
       
       int count=-100;
       char s[100];

        // Tăng điện áp lõi lên mức an toàn để chịu được tần số cao
       vreg_set_voltage(VREG_VOLTAGE_1_20);  // Điều chỉnh điện áp lõi lên 1.30V (Mức an toàn cho 250 MHz)
    // Ép xung hệ thống lên 250 MHz (Gấp đôi mặc định)
       set_sys_clock_khz(250000, true);
       stdio_init_all();
       multicore_launch_core1(core1_main);
       sleep_ms(100);
       gameboy_gpio_init();
       // Khởi tạo cấu trúc priv với con trỏ ROM và RAM
           priv.rom = gb_rom;
           struct gb_s gb;
           enum gb_init_error_e init_err;

     // Khởi tạo core Walnut-CGB (Đăng ký các hàm đọc/ghi ROM/RAM trên SDRAM của bạn)
           init_err = gb_init(&gb_context,
                            gb_rom_read,        // 1. Đọc ROM 8-bit
                            gb_rom_read_16bit,  // 2. Đọc ROM 16-bit
                            gb_rom_read_32bit,  // 3. Đọc ROM 32-bit (Hàm dual-fetch cực nhanh)
                            gb_cart_ram_read,   // 4. Đọc Save RAM
                            gb_cart_ram_write,  // 5. Ghi Save RAM
							gb_error,               // 6. Hàm xử lý lỗi hệ thống (Có thể để NULL)
							&priv);              // 7. Con trỏ Context riêng (Priv)

            if(init_err != GB_INIT_NO_ERROR) while(1);

            // Đăng ký hàm cập nhật Framebuffer
            gb_init_lcd(&gb_context, lcd_draw_line);
            
             gb_context.direct.joypad = 0xFF;
             
           while(!core1_ready) {
               // Đợi Core 1 sẵn sàng trước khi bắt đầu vòng lặp chính
               sleep_ms(10);
           }
           if (!gb_audio_init()) {
               printf("I2S audio initialization failed\n");
               while (true) {
                   tight_loop_contents();
               }
           }
           if (!gb_audio_set_volume(20)) {
               printf("Invalid I2S audio volume\n");
               while (true) {
                   tight_loop_contents();
               }
           }
           /*
           printf("I2S sine test: 1 kHz, 32768 Hz sample rate, 15 seconds\n");
           if (!gb_audio_play_sine_test(1000u, 15000u)) {
               printf("I2S sine test failed\n");
               while (true) {
                   tight_loop_contents();
               }
           }
           printf("I2S sine test complete; starting game\n");
           */
       static uint64_t previous_frame_start_us;
       static uint64_t frame_period_sum_us;
       static uint32_t frame_period_count;
       while(true){
            uint64_t start_time = time_us_64();
            if (previous_frame_start_us != 0) {
                frame_period_sum_us += start_time - previous_frame_start_us;
                ++frame_period_count;
            }
            previous_frame_start_us = start_time;
            //GB_Process_Input();
            gb_audio_begin_frame();
            gb_run_frame_dualfetch(&gb_context);
            if (!gb_audio_submit_frame()) {
                printf("I2S audio buffer overrun\n");
            }
	        
            multicore_fifo_push_blocking((uint32_t)priv.fb[priv.current_buffer]); // Gửi địa chỉ bộ đệm hiện tại cho Core 1 để hiển thị
             priv.current_buffer = 1 - priv.current_buffer; // Chuyển buffer để vẽ tiếp
           
            uint32_t frame_time = (uint32_t)(time_us_64() - start_time);
            
            while(frame_time < 16743) { // Đồng bộ tốc độ với chu kỳ khung hình Game Boy
                uint32_t remaining = 16743 - frame_time;
                if (remaining > 1000) {
                    sleep_us(remaining - 500);
                } else {
                    tight_loop_contents();
                }
                frame_time = (uint32_t)(time_us_64() - start_time);
            }
            if (frame_period_count >= 60) {
                uint32_t audio_underruns;
                uint32_t audio_buffer_drops;
                uint32_t audio_apu_event_drops;
                uint32_t average_period_us =
                    (uint32_t)(frame_period_sum_us / frame_period_count);
                gb_audio_get_stats(&audio_underruns, &audio_buffer_drops,
                                   &audio_apu_event_drops);
                printf("Frame avg: %lu us (%u FPS), I2S underruns=%lu buffer_drops=%lu APU event drops=%lu\n",
                       (unsigned long)average_period_us,
                       (unsigned)(1000000UL / average_period_us),
                       (unsigned long)audio_underruns,
                       (unsigned long)audio_buffer_drops,
                       (unsigned long)audio_apu_event_drops);
                frame_period_sum_us = 0;
                frame_period_count = 0;
            }
              gpio_put(LED, !gpio_get(LED));
       }
}


void core1_main() {
   PIO pio = pio0; // Dùng chung khối pio0
    uint sm_write = 0; // State Machine 0 chuyên GHI
    uint sm_read  = 1; // State Machine 1 chuyên ĐỌC

    // 2. Nạp chương trình GHI và ĐỌC vào bộ nhớ lệnh của pio0
    uint offset_write = pio_add_program(pio, &tft_parallel_program);
    uint offset_read  = pio_add_program(pio, &tft_8bit_read_program);
    sleep_ms(100); // Đảm bảo chương trình đã được nạp trước khi khởi tạo
    //printf("Core 1: Hệ thống render đồ họa đã kích hoạt thành công!\n");
    tft_gpio_init();
    st7789_init();
   
           st7789_clear_screen(Red); 
           sleep_ms(1000);
           st7789_clear_screen(Green); 
           sleep_ms(1000);         
           st7789_clear_screen(Blue); 
           sleep_ms(1000);  
           st7789_clear_screen(Black); 
           st7789_fillRect((320-160)/2,(240-144)/2, 160,144, Yellow);
           GUI_Text(0, 0, "RP2040 with ST7789",White, Black);
           sleep_ms(2000);  
           st7789_clear_screen(Black); 
       
           //tft_pio_dma_init();
           
           
          // Khởi tạo máy ĐỌC (Chân dữ liệu gốc là GPIO0, chân RD là GPIO11)
           tft_pio_write_dma_init(pio, sm_write, offset_write, TFT_D0, TFT_WR);  
           //tft_pio_read_init(pio, sm_read, offset_read, TFT_D0, TFT_RD); 
                
            //uint8_t id_data[4] = {0};
           
           //switch_to_read_mode(pio, sm_write, pio, sm_read, TFT_D0);
          // Hàm này bên trong sẽ tự tắt sm_write, bật sm_read để đọc, rồi trả lại trạng thái cũ
          // tft_read_register(pio, sm_write, pio, sm_read, TFT_D0, 0xD3, id_data, 4);
           //printf("LCD ID: %02X %02X %02X %02X\n", id_data[3], id_data[2], id_data[1], id_data[0]);
           //switch_to_write_mode(pio, sm_write, pio, sm_read, TFT_D0);   

           __GUI_Text(10, 20, "Gameboy Color code by Nguyen Dong",White, Black);   
           //sleep_ms(5000); 
           //st7789_set_window_pio(80, 48, 80 + TFT_WIDTH - 1, 48 + TFT_HEIGHT - 1);    
           tft_load_image_to_frame_buffer(logo_bin_start, 160, 144, 0, 0);
           tft_update_screen_pio_dma_nonblocking();
           sleep_ms(1000);   
           tft_load_image_to_frame_buffer(logo2_bin_start, 160, 144, 0, 0);
           tft_update_screen_pio_dma_nonblocking();
           sleep_ms(1000);   
           //tft_display_image_dma(logo3_bin_start,10,10, 160, 144);
           tft_load_image_to_frame_buffer(logo3_bin_start, 160, 144, 0, 0);
           tft_update_screen_pio_dma_nonblocking();               
           sleep_ms(5000); 
           st7789_fillRect_pio(0, 0, 320, 240, Blue);
             __GUI_Text(10, 20, "GameboyCGB code by Nguyen Dong",Yellow, Blue);  
             core1_ready = true;
    while (true) {
        
        // Core 1 sẽ đứng im (Block) tại đây để đợi Core 0 phát tín hiệu cho phép vẽ
        // Giá trị nhận về chính là địa chỉ vùng nhớ chứa bộ đệm cần phát ra màn hình
        uint32_t buffer_to_display = multicore_fifo_pop_blocking();
        if (frame_ready)
	       {
               
	            frame_ready = 0;
	            tft_update_screen_pio_dma_pure_async_with_ptr((uint16_t*)buffer_to_display, FRAME_BUFFER_SIZE);
                GB_Process_Input();
                //tft_update_screen_pio_dma_pure_async_with_ptr(priv.fb[priv.current_buffer], FRAME_BUFFER_SIZE);
                //priv.current_buffer = 1 - priv.current_buffer; // Chuyển buffer để v
                
                //tft_update_screen_pio_dma_nonblocking();   
                //priv.current_buffer = 1 - priv.current_buffer; // Chuyển buffer để vẽ tiếp  
      
	        }
      
    }
}