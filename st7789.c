#include "st7789.h"
#include "tft_parallel.pio.h" // File sinh ra tự động từ CMake
#include "hardware/dma.h"
#include "hardware/irq.h"
#include "AsciiLib.h"

// Biến lưu trữ ID của kênh DMA
int tft_dma_chan;
dma_channel_config dma_cfg;
// Khởi tạo bộ đệm khung hình (Frame Buffer) trong RAM của Pico
extern struct priv_t priv;
//uint16_t frame_buffer[FRAME_BUFFER_SIZE];
uint16_t *frame_buffer=priv.fb[0]; // Trỏ trực tiếp vào mảng fb trong cấu trúc priv để tiết kiệm RAM
volatile bool dma_transfer_done = true; // Cờ để theo dõi trạng thái hoàn thành DMA
volatile uint32_t isr_count = 0; // Biến đếm
void dma_handler();
void pio_tft_isr_handler();

void dma_handler() {
    // Kiểm tra xem có đúng là kênh DMA của TFT đã kích hoạt ngắt không
    if (dma_hw->ints0 & (1u << tft_dma_chan)) {
        
        // 1. BẮT BUỘC: Xóa cờ ngắt DMA, nếu không ngắt sẽ bị lặp vô hạn
        dma_hw->ints0 = (1u << tft_dma_chan);

        // 2. Chờ dữ liệu từ TX FIFO của PIO đẩy nốt ra ngoài chân phần cứng
        // (DMA xong nghĩa là RAM -> FIFO xong, cần đợi FIFO -> Chân TFT xong)
        while (!pio_sm_is_tx_fifo_empty(pio0, 0));
        
        // Bạn cũng có thể cần đợi thêm trạng thái hoạt động (TX stall hoặc Shift Register trống) 
        // tùy thuộc vào việc PIO của bạn có bộ đệm dịch (Shift Register) lớn hay không:
        // uint32_t sm_stall_mask = 1u << (PIO_FDEBUG_TXSTALL_LSB + 0);
        // pio0->fdebug = sm_stall_mask; // Xóa cờ cũ
        // while (!(pio0->fdebug & sm_stall_mask)); // Chờ trạng thái rỗng hoàn toàn

        // 3. Tự động kéo TFT_CS lên HIGH như bạn mong muốn
        gpio_put(TFT_CS, 1);
        dma_transfer_done = true; // Cập nhật cờ hoàn thành DMA để CPU có thể kiểm tra nếu cần
        isr_count++;

    }
}

// Hàm tạo độ trễ cực ngắn tính bằng Microseconds
inline void delay_us_inline(uint32_t us) {
    sleep_us(us);
}


void pio_tft_isr_handler() {
    // Kiểm tra xem có đúng là ngắt do State Machine 0 bị TXSTALL không thông qua mảng irq_ctrl
    if (pio0_hw->irq_ctrl[0].ints & (1u << (PIO_FDEBUG_TXSTALL_LSB + 0))) {
        
        // 1. Tự động kéo TFT_CS lên HIGH ngay khi phần cứng vừa đẩy xong byte cuối cùng
        gpio_put(TFT_CS, 1);

        // 2. BẮT BUỘC: Xóa cờ ngắt bằng cách ghi đè bit 1 vào thanh ghi fdebug của PIO
        pio0->fdebug = (1u << (PIO_FDEBUG_TXSTALL_LSB + 0));
        isr_count++;
        dma_transfer_done = true;
    }
}
void tft_pio_interrupt_init() {
    // 1. Tắt ngắt trên kênh DMA (nếu trước đó có bật) để tránh xung đột
    dma_channel_set_irq0_enabled(tft_dma_chan, false);

    // 2. Cấu hình đúng chuẩn SDK: Bật bit ngắt TXSTALL cho State Machine 0
    // Thanh ghi đích: irq_ctrl[0].inte (đường ngắt 0 của khối PIO)
    pio0_hw->irq_ctrl[0].inte |= (1u << (PIO_FDEBUG_TXSTALL_LSB + 0)); 

    // 3. Đăng ký hàm xử lý ngắt PIO0_IRQ_0 với CPU
    irq_set_exclusive_handler(PIO0_IRQ_0, pio_tft_isr_handler);

    // 4. Kích hoạt ngắt hệ thống
    irq_set_enabled(PIO0_IRQ_0, true);
}




void tft_dma_interrupt_init() {
    // 1. Cấu hình để kênh DMA này sinh ra ngắt trên đường IRQ 0 của CPU
    dma_channel_set_irq0_enabled(tft_dma_chan, true);

    // 2. Đăng ký hàm dma_handler làm hàm xử lý ngắt cho DMA_IRQ_0
    irq_set_exclusive_handler(DMA_IRQ_0, dma_handler);

    // 3. Kích hoạt ngắt hệ thống trên CPU
    irq_set_enabled(DMA_IRQ_0, true);
}
void tft_read_register(PIO pio_w, uint sm_w, PIO pio_r, uint sm_r, 
                       uint data_pin_base, uint8_t cmd, 
                       uint8_t *result_buffer, uint32_t bytes_to_read) 
{
    // --- BƯỚC 1: CHUẨN BỊ VÀ GỬI LỆNH ĐỌC (BẰNG MÁY GHI) ---
    // Chọn chip LCD
    gpio_put(TFT_CS, 0);
    
    // Đặt chân DC = 0 (Gửi lệnh)
    gpio_put(TFT_DC, 0);
    
    // Đẩy mã lệnh vào TX FIFO của máy ghi (Ví dụ: cmd = 0xD3 để đọc ID ILI9341)
    pio_sm_put_blocking(pio_w, sm_w, (uint32_t)cmd);
     
     //while (!pio_sm_is_tx_fifo_empty(pio_w, sm_w) || pio_w->sm[sm_w].shiftctrl & PIO_SM0_SHIFTCTRL_AUTOPULL_BITS) {
       
    //}
     
    
    while(!pio_sm_is_tx_fifo_empty(pio_w, sm_w)) {
       
    }; // Chờ gửi xong dữ liệu
    uint32_t stall_mask = (1u << (PIO_FDEBUG_TXSTALL_LSB + 0));
    pio_w->fdebug = stall_mask;
    while (!(pio_w->fdebug & stall_mask));
    
    // Chờ thêm một khoảng rất ngắn để đảm bảo xung ghi (WR) cuối cùng đã kéo lên CAO ổn định
    sleep_us(5);

    // --- BƯỚC 2: CHUYỂN ĐỔI CHẾ ĐỘ PHẦN CỨNG (SANG MÁY ĐỌC) ---
    // 1. Tạm dừng máy GHI
    pio_sm_set_enabled(pio_w, sm_w, false);
    
    // 2. Chuyển hướng 8 chân dữ liệu D0-D7 sang INPUT để nhận tín hiệu từ LCD
    pio_sm_set_consecutive_pindirs(pio_r, sm_r, data_pin_base, 8, false); 
    
    // 3. Đặt chân DC = 1 (Báo cho LCD biết các chu kỳ tiếp theo là đọc DỮ LIỆU)
    gpio_put(TFT_DC, 1);
    //gpio_put(TFT_CS, 0);
    // 4. Xóa sạch bộ đệm RX FIFO của máy đọc để tránh dữ liệu rác cũ
    pio_sm_clear_fifos(pio_r, sm_r);

    
    // 5. Kích hoạt máy ĐỌC bắt đầu chạy vòng lặp kích xung RD
    pio_sm_set_enabled(pio_r, sm_r, true);

    // --- BƯỚC 3: ĐỌC DỮ LIỆU VỀ RAM VÀO BUFFER (CPU THỦ CÔNG) ---
    // Do số lượng byte đọc từ thanh ghi rất ít (thường từ 1 đến 4 byte), 
    // chúng ta dùng CPU đọc trực tiếp từ RX FIFO cho đơn giản và nhanh gọn, không cần DMA.
    
    uint32_t bytes_read = 0;
    uint32_t temp_word = 0;
    //pio_sm_put_blocking(pio_r, sm_r, 0x1234AA55);
    sleep_us(5);
 #if 0  
    for(int i = 0; i < 4; i++)
    {
      
        while (pio_sm_is_rx_fifo_empty(pio_r, sm_r)) {
            
        }
         sleep_us(5);
        temp_word = pio_sm_get_blocking(pio_r, sm_r);
      
        result_buffer[3-i] = temp_word& 0xFF;
       
    }
 #else    
        while (pio_sm_is_rx_fifo_empty(pio_r, sm_r)) {
            
        }
         sleep_us(5);
        temp_word = pio_sm_get_blocking(pio_r, sm_r);
      
        result_buffer[3] = (temp_word >> 24) & 0xFF;
        result_buffer[2] = (temp_word >> 16) & 0xFF;
        result_buffer[1] = (temp_word >> 8) & 0xFF;
        result_buffer[0] = temp_word & 0xFF;
 #endif     
    // --- BƯỚC 4: KHÔI PHỤC LẠI TRẠNG THÁI GHI BAN ĐẦU ---
    // 1. Dừng máy ĐỌC
    pio_sm_set_enabled(pio_r, sm_r, false);
    
    // 2. Chuyển hướng 8 chân dữ liệu D0-D7 quay lại OUTPUT để chuẩn bị vẽ hình
    pio_sm_set_consecutive_pindirs(pio_w, sm_w, data_pin_base, 8, true);
    
    // 3. Bật lại máy GHI
    pio_sm_set_enabled(pio_w, sm_w, true);
    
    // Hủy chọn chip LCD
    gpio_put(TFT_CS, 1);
}
// Giả sử: SM_WRITE (máy ghi) và SM_READ (máy đọc) nằm cùng hoặc khác khối PIO
void switch_to_read_mode(PIO pio_w, uint sm_w, PIO pio_r, uint sm_r, uint data_base) {
    // 1. Tạm dừng State Machine Ghi
    pio_sm_set_enabled(pio_w, sm_w, false);

    // 2. Chuyển hướng 8 chân dữ liệu sang INPUT
    pio_sm_set_consecutive_pindirs(pio_r, sm_r, data_base, 8, false);

    // 3. Bật State Machine Đọc để bắt đầu nhận dữ liệu
    pio_sm_set_enabled(pio_r, sm_r, true);
}

void switch_to_write_mode(PIO pio_w, uint sm_w, PIO pio_r, uint sm_r, uint data_base) {
    // 1. Dừng State Machine Đọc
    pio_sm_set_enabled(pio_r, sm_r, false);

    // 2. Chuyển hướng 8 chân dữ liệu quay lại OUTPUT
    pio_sm_set_consecutive_pindirs(pio_w, sm_w, data_base, 8, true);

    // 3. Bật lại State Machine Ghi để tiếp tục vẽ hình
    pio_sm_set_enabled(pio_w, sm_w, true);
}

void tft_pio_read_init(PIO pio, uint sm, uint offset, uint data_pin_base, uint rd_pin) {
    // 1. Cấu hình ban đầu chân dữ liệu là INPUT để chuẩn bị đọc
    pio_sm_set_consecutive_pindirs(pio, sm, data_pin_base, 8, false); // false = Input
    for (int i = 0; i < 8; i++) {
        pio_gpio_init(pio, data_pin_base + i);
        gpio_pull_up(data_pin_base + i);  
    }

    // 2. Cấu hình chân RD làm Output (Chân Side-set)
    
    pio_sm_set_consecutive_pindirs(pio, sm, rd_pin, 1, true); // true = Output
    pio_gpio_init(pio, rd_pin);
    pio_sm_config c = tft_8bit_read_program_get_default_config(offset);

    // 3. Thiết lập các chân chức năng cho PIO
    sm_config_set_in_pins(&c, data_pin_base);
    sm_config_set_sideset_pins(&c, rd_pin);

    // 4. KÍCH HOẠT AUTOPUSH (Tham số 2 = true, Tham số 3 = 32 bit)
    // Tự động đẩy dữ liệu vào RX FIFO khi nhận đủ 4 byte (32 bit)
    sm_config_set_in_shift(&c, false, false, 32);

    // 5. Thiết lập DIV = 4.0 (Giữ nguyên tốc độ đồng bộ)
    float div = (float)250000000.0f / 15000000.0f;
    sm_config_set_clkdiv(&c, div);

    pio_sm_init(pio, sm, offset, &c);
    //pio_sm_set_enabled(pio, sm, true);
}
void tft_pio_write_dma_init(PIO pio, uint sm, uint offset, uint data_pin_base, uint wr_pin) {
    // 1. Cấu hình ban đầu chân dữ liệu là OUTPUT để chuẩn bị ghi
    gpio_put(TFT_WR, 0);
    pio_sm_set_consecutive_pindirs(pio, sm, data_pin_base, 8, true); // true = Output
    for (int i = 0; i < 8; i++) {
        pio_gpio_init(pio, data_pin_base + i);
        gpio_pull_up(data_pin_base + i);  
    }

    // 2. Cấu hình chân WR làm Output (Chân Side-set)
    
    
    pio_sm_set_consecutive_pindirs(pio, sm, wr_pin, 1, true); // true = Output   
    pio_gpio_init(pio, wr_pin); 
    //gpio_set_outover(wr_pin, GPIO_OVERRIDE_INVERT); 
    pio_sm_config c = tft_parallel_program_get_default_config(offset);

    // 3. Thiết lập các chân chức năng cho PIO
    sm_config_set_out_pins(&c, data_pin_base, 8);
    sm_config_set_sideset_pins(&c, wr_pin);

    // 4. KÍCH HOẠT AUTOPUSH (Tham số 2 = true, Tham số 3 = 32 bit)
    // Tự động đẩy dữ liệu vào TX FIFO khi có dữ liệu sẵn sàng
    sm_config_set_out_shift(&c, false, true, 32);

    // 5. Thiết lập DIV = 4.0 (Giữ nguyên tốc độ đồng bộ)
     float div = (float)250000000.0f / 40000000.0f;
    sm_config_set_clkdiv(&c, div);

    pio_sm_init(pio, sm, offset, &c);
    pio_sm_set_enabled(pio, sm, true);

     // 4. CẤU HÌNH DMA ĐỔ DỮ LIỆU VÀO PIO
    tft_dma_chan = dma_claim_unused_channel(true);
    dma_cfg = dma_channel_get_default_config(tft_dma_chan);
    
    // Chuyển sang kích thước 32-bit (DMA nạp 1 lần 4 byte vào PIO để đạt băng thông cao nhất)
    channel_config_set_transfer_data_size(&dma_cfg, DMA_SIZE_32);
    channel_config_set_read_increment(&dma_cfg, true);
    channel_config_set_write_increment(&dma_cfg, false);
    
    // ĐỒNG BỘ (DREQ): Chỉ cho phép DMA truyền dữ liệu khi bộ đệm FIFO của PIO còn chỗ trống
    channel_config_set_dreq(&dma_cfg, pio_get_dreq(pio, sm, true));

    tft_dma_interrupt_init();
}
void tft_pio_dma_init() {
    PIO pio = pio0; // Sử dụng khối PIO số 0
    uint sm = 0;   // Sử dụng State Machine số 0

    // 1. Nạp chương trình PIO vào bộ nhớ của khối PIO
    uint offset = pio_add_program(pio, &tft_parallel_program);

    // 2. Cấu hình các chân GPIO cho PIO điều khiển
    // Thiết lập GP0 là chân xuất dữ liệu cơ sở (Out Pins cho 8 chân liên tiếp GP0-GP7)
    pio_sm_set_consecutive_pindirs(pio, sm, TFT_D0, 8, true);
    for(int i=0; i<8; i++) pio_gpio_init(pio, TFT_D0 + i);

    // Thiết lập chân WR (GP11) làm chân Side-set điều khiển xung nhịp
    pio_sm_set_consecutive_pindirs(pio, sm, TFT_WR, 1, true);
    pio_gpio_init(pio, TFT_WR);

    // 3. Khởi tạo cấu hình State Machine
    pio_sm_config c = tft_parallel_program_get_default_config(offset);
    
    // Gắn các chân chức năng vào cấu hình
    sm_config_set_out_pins(&c, TFT_D0, 8);
    sm_config_set_sideset_pins(&c, TFT_WR);
    

    // Cấu hình thanh ghi dịch (Shift Register): Dịch từ phải sang trái (Shift Right = false), 
    // Tự động nạp lại dữ liệu khi đủ 32 bit (Autopull = true), ngưỡng nạp là 32 bit
    sm_config_set_out_shift(&c, false, true, 32); 

    // Chia tần số nếu cần (Mặc định chạy bằng xung clock hệ thống 250MHz cho tốc độ tối đa)
    sm_config_set_clkdiv(&c, 4.0f); 

    // Khởi động State Machine
    pio_sm_init(pio, sm, offset, &c);
    pio_sm_set_enabled(pio, sm, true);

    // 4. CẤU HÌNH DMA ĐỔ DỮ LIỆU VÀO PIO
    tft_dma_chan = dma_claim_unused_channel(true);
    dma_cfg = dma_channel_get_default_config(tft_dma_chan);
    
    // Chuyển sang kích thước 32-bit (DMA nạp 1 lần 4 byte vào PIO để đạt băng thông cao nhất)
    channel_config_set_transfer_data_size(&dma_cfg, DMA_SIZE_32);
    channel_config_set_read_increment(&dma_cfg, true);
    channel_config_set_write_increment(&dma_cfg, false);
    
    // ĐỒNG BỘ (DREQ): Chỉ cho phép DMA truyền dữ liệu khi bộ đệm FIFO của PIO còn chỗ trống
    channel_config_set_dreq(&dma_cfg, pio_get_dreq(pio, sm, true));

    tft_dma_interrupt_init();
    //tft_pio_interrupt_init(); 
}
// Hàm hỗ trợ gửi 1 byte lệnh tới ST7789
void st7789_write_cmd(uint8_t cmd) {
    gpio_put(TFT_DC, 0); // DC = 0: Lệnh
    gpio_put(TFT_CS, 0);
    pio_sm_put_blocking(pio0, 0, (uint32_t)cmd);
    while(!pio_sm_is_tx_fifo_empty(pio0, 0)); // Chờ gửi xong lệnh
    uint32_t stall_mask = (1u << (PIO_FDEBUG_TXSTALL_LSB + 0));
    pio0->fdebug = stall_mask;
    while (!(pio0->fdebug & stall_mask));
    gpio_put(TFT_CS, 1);
}

// Hàm hỗ trợ gửi 1 byte dữ liệu tới ST7789
void st7789_write_data32bit(uint32_t data) {
    gpio_put(TFT_DC, 1); // DC = 1: Dữ liệu
    gpio_put(TFT_CS, 0);
    pio_sm_put_blocking(pio0, 0, (uint32_t)data);
    while(!pio_sm_is_tx_fifo_empty(pio0, 0)); // Chờ gửi xong dữ liệu
    uint32_t stall_mask = (1u << (PIO_FDEBUG_TXSTALL_LSB + 0));
    pio0->fdebug = stall_mask;
    while (!(pio0->fdebug & stall_mask));
    gpio_put(TFT_CS, 1);
}

// Hàm thiết lập cửa sổ vẽ chuẩn chip ST7789
void st7789_set_window_pio(uint16_t x0, uint16_t y0, uint16_t x1, uint16_t y1) {
    st7789_write_cmd(0x2A); // Thiết lập cột (X)
    
    st7789_write_data32bit((uint32_t)x0 << 16 | (uint32_t)(x1 & 0xFFFF));
    
    st7789_write_cmd(0x2B); // Thiết lập hàng (Y)
    st7789_write_data32bit((uint32_t)y0 << 16 | (uint32_t)(y1 & 0xFFFF));
   
    st7789_write_cmd(0x2C); // Lệnh bắt đầu ghi RAM (Memory Write)
    // Sau lệnh này, toàn bộ dữ liệu DMA đổ vào sẽ là pixel hiển thị
}
void st7789_fillRect_pio(int16_t x, int16_t y, int16_t w, int16_t h, uint16_t color)
{

  st7789_set_window_pio(x, y, x + w - 1, y + h - 1);
  gpio_put(TFT_DC, 1);
  gpio_put(TFT_CS, 0);
  uint32_t total_pixels = w * h;   
  for (uint32_t i = 0; i < (total_pixels/2); i++) {
        pio_sm_put_blocking(pio0, 0, (uint32_t)color<<16 | (uint32_t)(color & 0xFFFF));
        while(!pio_sm_is_tx_fifo_empty(pio0, 0)); // Chờ gửi xong dữ liệu
        uint32_t stall_mask = (1u << (PIO_FDEBUG_TXSTALL_LSB + 0));
        pio0->fdebug = stall_mask;
        while (!(pio0->fdebug & stall_mask));
    }
    gpio_put(TFT_CS, 1);
  
}
void tft_display_image_dma(const uint8_t *img_ptr, uint16_t x, uint16_t y, uint16_t w, uint16_t h) {
   
    dma_channel_wait_for_finish_blocking(tft_dma_chan);
    while(dma_transfer_done == false); // Chờ cho đến khi DMA hoàn thành (Cờ được cập nhật trong hàm ngắt) 
    dma_transfer_done = false;
    st7789_set_window_pio(x, y, x + w - 1, y + h - 1);
    // 4. Thiết lập chân điều khiển ở chế độ nhận dữ liệu Pixel
    gpio_put(TFT_DC, 1); 
    gpio_put(TFT_CS, 0); // Hạ CS xuống thấp để bắt đầu nhận luồng dữ liệu

    // Tính toán số lượng từ 32-bit cần truyền (1 pixel = 2 byte, nên nhân 2 rồi chia 4)
    uint32_t total_bytes = w * h ;
    uint32_t total_words = total_bytes / 2;

    // 5. Cấu hình DMA bốc dữ liệu trực tiếp từ con trỏ ảnh (Flash/RAM) đổ vào PIO
    dma_channel_configure(
        tft_dma_chan,
        &dma_cfg,
        &pio0->txf[0],                       // Đích: FIFO của PIO
        img_ptr,                             // Nguồn: Con trỏ tới mảng dữ liệu ảnh
        total_words,                         // Số lượng từ 32-bit
        true                                 // Khởi chạy ngay lập tức
    );

    // CPU lập tức thoát ra, ngắt pio_tft_isr_handler cũ sẽ tự động kéo TFT_CS lên 1 khi ảnh truyền xong!
}
void tft_update_screen_pio_dma_nonblocking() {
    // Nếu DMA cũ vẫn đang chạy, có thể chọn đợi hoặc bỏ qua khung hình này
    /*
    if (dma_channel_is_busy(tft_dma_chan)) {
        return; // Hoặc 
    }*/

    dma_channel_wait_for_finish_blocking(tft_dma_chan);
    while(dma_transfer_done == false); // Chờ cho đến khi DMA hoàn thành (Cờ được cập nhật trong hàm ngắt 
    dma_transfer_done = false;
    
    st7789_set_window_pio(80, 48, 80 + TFT_WIDTH - 1, 48 + TFT_HEIGHT - 1);
    gpio_put(TFT_DC, 1);
    gpio_put(TFT_CS, 0); // Kéo xuống LOW để bắt đầu truyền dữ liệu
    frame_buffer = priv.fb[priv.current_buffer]; 
    // Cấu hình và kích hoạt DMA (Tham số cuối cùng là true = Chạy ngay)
    dma_channel_configure(
        tft_dma_chan,
        &dma_cfg,
        &pio0->txf[0],                       
        (void *)frame_buffer,                                          
        FRAME_BUFFER_SIZE/2,               
        true                                 
    );

    // Hàm kết thúc tại đây, CPU tự do thực thi code khác trong khi DMA đang chạy ngầm
}
void tft_update_screen_pio_dma_pure_async_with_ptr(uint16_t* buffer, uint32_t buffer_size) {
     dma_channel_wait_for_finish_blocking(tft_dma_chan);
     while(dma_transfer_done == false); // Chờ cho đến khi DMA hoàn thành (Cờ được cập nhật trong hàm ngắt) 
  

    dma_channel_wait_for_finish_blocking(tft_dma_chan);
    while(dma_transfer_done == false); // Chờ cho đến khi DMA hoàn thành (Cờ được cập nhật trong hàm ngắt 
    dma_transfer_done = false;
    
    st7789_set_window_pio(80, 48, 80 + TFT_WIDTH - 1, 48 + TFT_HEIGHT - 1);
    gpio_put(TFT_DC, 1);
    gpio_put(TFT_CS, 0); // Kéo xuống LOW để bắt đầu truyền dữ liệu
    
    dma_channel_configure(
        tft_dma_chan,
        &dma_cfg,
        &pio0->txf[0],                       
        (void *)buffer,                                          
        buffer_size/2,               
        true                                 
    );    
}
// Hàm cập nhật màn hình qua PIO + DMA
void tft_update_screen_pio_dma() {
    st7789_set_window(0, 0, TFT_WIDTH - 1, TFT_HEIGHT - 1);
    gpio_put(TFT_DC, 1);
    gpio_put(TFT_CS, 0);

    // Kích hoạt DMA đổ thẳng vào địa chỉ TX FIFO của State Machine
    dma_channel_configure(
        tft_dma_chan,
        &dma_cfg,
        &pio0->txf[0],                       // Địa chỉ Đích: Bộ đệm FIFO của PIO State Machine 0
        frame_buffer,                        // Địa chỉ Nguồn: Bộ đệm RAM
        FRAME_BUFFER_SIZE / 2,               // Chia 4 vì chúng ta đang truyền dưới dạng từ 32-bit (4 byte)
        true                                 // Chạy ngay
    );

    dma_channel_wait_for_finish_blocking(tft_dma_chan);
    
    // Chờ thêm một chút để đảm bảo dữ liệu cuối cùng trong FIFO của PIO đã được đẩy hết ra ngoài chân phần cứng
    while (!pio_sm_is_tx_fifo_empty(pio0, 0));
    
    gpio_put(TFT_CS, 1);
}

// Hàm khởi tạo cấu hình các chân GPIO trên Pico C SDK
void tft_gpio_init() {
    // 1. Khởi tạo 8 chân dữ liệu (GP0 -> GP7) cùng lúc làm Output
    for (int i = 0; i < 8; i++) {
        gpio_init(TFT_D0 + i);
        gpio_set_dir(TFT_D0 + i, GPIO_OUT);
    }   
    
    // 2. Khởi tạo các chân điều khiển
    gpio_init(TFT_CS);  gpio_set_dir(TFT_CS, GPIO_OUT);
    gpio_init(TFT_DC);  gpio_set_dir(TFT_DC, GPIO_OUT);
    gpio_init(TFT_WR);  gpio_set_dir(TFT_WR, GPIO_OUT);
    gpio_init(TFT_RST); gpio_set_dir(TFT_RST, GPIO_OUT);
    gpio_init(TFT_RD);  gpio_set_dir(TFT_RD, GPIO_OUT);
    // Set trạng thái ban đầu ổn định cho màn hình
    gpio_put(TFT_CS, 1);
    gpio_put(TFT_DC, 1);
    gpio_put(TFT_WR, 1);
    gpio_put(TFT_RD, 1);
    gpio_put(TFT_RST, 1);
}

// HÀM GHI DỮ LIỆU 8-BIT TỐC ĐỘ CAO (Dùng Register Masking)
// Hàm này ghi đè trực tiếp 8 bit đầu tiên của thanh ghi GPIO mà không ảnh hưởng tới chân khác
inline void tft_write_bus(uint8_t data) {
    // Sio_hw->gpio_out là thanh ghi đầu ra trực tiếp của RP2040
    // Xóa 8 bit đầu tiên (0xFF) và thay thế bằng dữ liệu 8-bit mới
    sio_hw->gpio_togl = (sio_hw->gpio_out ^ (uint32_t)data) & 0xFF; 

    // Tạo một xung WR (Tích cực mức thấp) nhằm đẩy dữ liệu vào IC Driver màn hình
    gpio_put(TFT_WR, 0); 
    __asm volatile ("nop"); // Trễ 1 chu kỳ clock hệ thống (~8ns ở 125MHz) nhằm đảm bảo màn hình nhận kịp
    __asm volatile ("nop"); 
    __asm volatile ("nop"); 
    __asm volatile ("nop"); 
    __asm volatile ("nop"); 
    __asm volatile ("nop"); 
    __asm volatile ("nop"); 
    __asm volatile ("nop"); 
    gpio_put(TFT_WR, 1);
}

// Hàm gửi một Lệnh (Command / Register Address) tới màn hình
void tft_write_command(uint8_t cmd) {
    gpio_put(TFT_DC, 0); // Kéo DC xuống thấp báo hiệu gửi Lệnh
    gpio_put(TFT_CS, 0); // Chọn màn hình
    tft_write_bus(cmd);
    gpio_put(TFT_CS, 1); // Bỏ chọn màn hình
}

// Hàm gửi một Byte Dữ liệu (Data) tới màn hình
void tft_write_data8(uint8_t data) {
    gpio_put(TFT_DC, 1); // Kéo DC lên cao báo hiệu gửi Dữ liệu
    gpio_put(TFT_CS, 0); // Chọn màn hình
    tft_write_bus(data);
    gpio_put(TFT_CS, 1); // Bỏ chọn màn hình
}

// Hàm gửi một Màu sắc RGB565 (16-bit) ra màn hình (Phải chia làm 2 lần gửi 8-bit)
void tft_write_data16(uint16_t color) {
    gpio_put(TFT_DC, 1);
    gpio_put(TFT_CS, 0);
    tft_write_bus((uint8_t)(color >> 8));   // Byte cao (MSB) trước
    tft_write_bus((uint8_t)(color & 0xFF)); // Byte thấp (LSB) sau
}

// Hàm thực hiện Reset cứng màn hình TFT
void tft_reset() {
    gpio_put(TFT_RST, 1);
    sleep_ms(5);
    gpio_put(TFT_RST, 0);
    sleep_ms(15);
    gpio_put(TFT_RST, 1);
    sleep_ms(15);
}

void st7789_set_window(uint16_t x0, uint16_t y0, uint16_t x1, uint16_t y1) {
    tft_write_command(0x2A); // Column Address Set (CASET)
    tft_write_data8(x0 >> 8); tft_write_data8(x0 & 0xFF);
    tft_write_data8(x1 >> 8); tft_write_data8(x1 & 0xFF);

    tft_write_command(0x2B); // Row Address Set (RASET)
    tft_write_data8(y0 >> 8); tft_write_data8(y0 & 0xFF);
    tft_write_data8(y1 >> 8); tft_write_data8(y1 & 0xFF);

    tft_write_command(0x2C); // Memory Write (RAMWR)
}
void disp_setrect (
	int left,		
	int right,	
	int top,		
	int bottom	
)
{
	
  // 1. Thi?t l?p d?i c?t (X)
    tft_write_command(0x2A); 
    tft_write_data8(left >> 8);      // Byte cao t?a d? b?t d?u
    tft_write_data8(left& 0xFF);    // Byte th?p t?a d? b?t d?u
    tft_write_data8(right >> 8);        // Byte cao t?a d? k?t th�c
    tft_write_data8(right & 0xFF);      // Byte th?p t?a d? k?t th�c

    // 2. Thi?t l?p d?i h�ng (Y)
    tft_write_command(0x2B); 
    tft_write_data8(top >> 8);
    tft_write_data8(top & 0xFF);
    tft_write_data8(bottom >> 8);
    tft_write_data8(bottom & 0xFF);

    // 3. Chu?n b? ghi v�o b? nh? RAM c?a LCD
    tft_write_command(0x2C); 	  
	  return;
}
// Ví dụ hàm xóa màn hình cho ST7789 kích thước 240x320
void st7789_clear_screen(uint16_t color) {
    // Nếu màn hình của bạn là 240x240, hãy đổi thành (0, 0, 239, 239)
    st7789_set_window(0, 0, 319, 239); 
    
    gpio_put(TFT_DC, 1);
    gpio_put(TFT_CS, 0);
    
    uint32_t total_pixels = 240 * 320; 
    for (uint32_t i = 0; i < total_pixels; i++) {
        // Gửi Byte cao trước, Byte thấp sau qua bus 8-bit
        tft_write_bus((uint8_t)(color >> 8));
        tft_write_bus((uint8_t)(color & 0xFF));
    }
    gpio_put(TFT_CS, 1);
}
void st7789_fillRect(int16_t x, int16_t y, int16_t w, int16_t h, uint16_t color)
{


 
  st7789_set_window(x, y, x + w - 1, y + h - 1);
  gpio_put(TFT_DC, 1);
  gpio_put(TFT_CS, 0);
  uint32_t total_pixels = w * h;   
  for (uint32_t i = 0; i < total_pixels; i++) {
        // Gửi Byte cao trước, Byte thấp sau qua bus 8-bit
        tft_write_bus((uint8_t)(color >> 8));
        tft_write_bus((uint8_t)(color & 0xFF));
    }
    gpio_put(TFT_CS, 1);
  
}

void st7789_init() {
    //printf("Bắt đầu Reset cứng ST7789...\n");
    tft_reset(); // Kích hoạt chân RST

    // 1. Reset phần mềm (Software Reset)
    tft_write_command(ST7789_SWRESET);
    sleep_ms(150); // Chờ IC khởi động lại bộ nhớ

    // 2. Thoát chế độ ngủ (Sleep Out)
    tft_write_command(ST7789_SLPOUT);
    sleep_ms(120); // BẮT BUỘC phải chờ ít nhất 120ms trước khi gửi lệnh tiếp theo

    // 3. Cấu hình chế độ quét bộ nhớ (MADCTL)
    // Cấu hình hướng hiển thị, thứ tự màu RGB (0x00 là mặc định Portrait)
    // Thay đổi giá trị này (0x00, 0x60, 0xC0, 0xA0) nếu màn hình bị ngược hoặc xoay ngang
    tft_write_command(ST7789_MADCTL);
    tft_write_data8(0x60); 

    // 4. Định dạng màu sắc hiển thị (Interface Pixel Format)
    // Cấu hình chế độ 16-bit màu per pixel (RGB565) cho cả cấu hình MCU và Graphic
    tft_write_command(ST7789_COLMOD);
    tft_write_data8(0x55); // 0x55 định nghĩa chuẩn 16-bit
    sleep_ms(10);

    // 5. Cấu hình Porch (Tối ưu tần số quét và đồng bộ khung hình)
    tft_write_command(0xB2);
    tft_write_data8(0x0C);
    tft_write_data8(0x0C);
    tft_write_data8(0x00);
    tft_write_data8(0x33);
    tft_write_data8(0x33);

    // 6. Cấu hình điện áp cổng (Gate Control)
    tft_write_command(0xB7);
    tft_write_data8(0x35);

    // 7. Cấu hình VCOM (Điện áp tương phản của màn hình IPS)
    tft_write_command(0xBB);
    tft_write_data8(0x19); // Thường dao động từ 0x15 đến 0x25 tùy hãng LCD

    // 8. Cấu hình mạch nguồn nội bộ (Power Control)
    tft_write_command(0xC0); // LCMCTRL
    tft_write_data8(0x2C);
    tft_write_command(0xC2); // VDV and VRH Enable
    tft_write_data8(0x01);
    tft_write_command(0xC3); // VRH Set
    tft_write_data8(0x12);   
    tft_write_command(0xC4); // VDV Set
    tft_write_data8(0x20);

    // 9. Cấu hình tốc độ khung hình (Frame Rate Control - 60Hz)
    tft_write_command(0xC6);
    tft_write_data8(0x0F); // 0x0F tương đương 60 khung hình/giây

    // 10. Bật chế độ Đảo màu (Display Inversion ON)
    // LƯU Ý: Phần lớn màn hình ST7789 IPS yêu cầu bật INVON (0x21) để hiển thị đúng màu.
    // Nếu bạn thấy màu sắc bị âm bản (ví dụ màu Đỏ biến thành Xanh), hãy đổi thành ST7789_INVOFF (0x20)
    //tft_write_command(ST7789_INVON); 
    sleep_ms(10);

    // 11. Bật chế độ hiển thị thông thường (Normal Display Mode On)
    tft_write_command(ST7789_NORON);
    sleep_ms(10);

    // 12. Bật màn hình (Display ON)
    tft_write_command(ST7789_DISPON);
    sleep_ms(50); // Cho phép IC xuất tín hiệu ra ma trận điểm ảnh
    //printf("ST7789 đã sẵn sàng hiển thị!\n");
}

void __disp_setrect (
	int left,		
	int right,	
	int top,		
	int bottom	
)
{
    //while(dma_transfer_done == false); // Chờ cho đến khi DMA hoàn thành (Cờ được cập nhật trong hàm ngắt) 
    //dma_transfer_done = false;
	
  // 1. Thi?t l?p d?i c?t (X)
    st7789_write_cmd(0x2A); 
    st7789_write_data32bit((uint32_t)left << 16 | (uint32_t)(right & 0xFFFF));
    // 2. Thi?t l?p d?i h�ng (Y)
    st7789_write_cmd(0x2B); 
    st7789_write_data32bit((uint32_t)top << 16 | (uint32_t)(bottom & 0xFFFF));
   
    // 3. Chu?n b? ghi vo b? nh? RAM c?a LCD
    st7789_write_cmd(0x2C); 	  
	  return;
}
void __PutChar(unsigned short Xpos,unsigned short Ypos,unsigned char c,unsigned short charColor,unsigned short bkColor)
{
  unsigned short i=0;
  unsigned short j=0;
  unsigned char buffer[16];
  unsigned char tmp_char=0;

  GetASCIICode(buffer,c);  /* ȡ��ģ���� */
	__disp_setrect (Xpos,Xpos+7,Ypos,	Ypos+15);
    gpio_put(TFT_DC, 1);
  gpio_put(TFT_CS, 0); 
  for (i=0;i<16;i++)
  {
    tmp_char=buffer[i];
    for (j=0;j<8;j+=2)
    {
      uint32_t pixel1_color = (tmp_char >> (7-j)) & 0x01 ? charColor : bkColor;
      uint32_t pixel2_color = (tmp_char >> (7-(j+1))) & 0x01 ? charColor : bkColor;
    
      pio_sm_put_blocking(pio0, 0, (uint32_t)pixel1_color << 16 | (uint32_t)pixel2_color);
      while(!pio_sm_is_tx_fifo_empty(pio0, 0)); // Chờ gửi xong dữ liệu
      uint32_t stall_mask = (1u << (PIO_FDEBUG_TXSTALL_LSB + 0));
      pio0->fdebug = stall_mask;
      while (!(pio0->fdebug & stall_mask));
    
    }
  }
  gpio_put(TFT_CS, 1); 
}
void __GUI_Text(uint16_t Xpos, uint16_t Ypos, uint8_t *str,uint16_t Color, uint16_t bkColor)
{
uint8_t TempChar;
 do
  {
    TempChar=*str++;  
    __PutChar(Xpos,Ypos,TempChar,Color,bkColor);    
    if (Xpos<  DISP_VER_RESOLUTION -8)
    {
      Xpos+=8;
    } 
    else if (Ypos< DISP_HOR_RESOLUTION-16)
    {
      Xpos=0;
      Ypos+=16;
    }   
    else
    {
      Xpos=0;
      Ypos=0;
    }    
  }
  while (*str!=0);
}
void PutChar(unsigned short Xpos,unsigned short Ypos,unsigned char c,unsigned short charColor,unsigned short bkColor)
{
  unsigned short i=0;
  unsigned short j=0;
  unsigned char buffer[16];
  unsigned char tmp_char=0;

  GetASCIICode(buffer,c);  /* ȡ��ģ���� */
	disp_setrect (Xpos,Xpos+7,Ypos,	Ypos+15);
    gpio_put(TFT_DC, 1);
  gpio_put(TFT_CS, 0); 
  for (i=0;i<16;i++)
  {
    tmp_char=buffer[i];
    for (j=0;j<8;j++)
    {
      if ( (tmp_char >> 7-j) & 0x01 == 0x01)
        {
            //tft_write_data16(charColor); 
            tft_write_bus((uint8_t)(charColor >> 8));
            tft_write_bus((uint8_t)(charColor & 0xFF));
				
        }
        else
        {
			//tft_write_data16(bkColor);
            tft_write_bus((uint8_t)(bkColor >> 8));
            tft_write_bus((uint8_t)(bkColor & 0xFF));        
        }
    }
  }
  gpio_put(TFT_CS, 1); 
}
void GUI_Text(uint16_t Xpos, uint16_t Ypos, uint8_t *str,uint16_t Color, uint16_t bkColor)
{
uint8_t TempChar;
 do
  {
    TempChar=*str++;  
    PutChar(Xpos,Ypos,TempChar,Color,bkColor);    
    if (Xpos< DISP_HOR_RESOLUTION -8)
    {
      Xpos+=8;
    } 
    else if (Ypos< DISP_VER_RESOLUTION -16)
    {
      Xpos=0;
      Ypos+=16;
    }   
    else
    {
      Xpos=0;
      Ypos=0;
    }    
  }
  while (*str!=0);
}
// Hàm chuyển đổi từ hệ màu RGB 8-bit truyền thống sang RGB565 16-bit của màn hình
inline uint16_t rgb565(uint8_t r, uint8_t g, uint8_t b) {
    return ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3);
}

// Hàm lấp đầy frame buffer bằng một màu chỉ định
void tft_fill_frame_buffer(uint16_t color_16bit) {
    // Ép kiểu con trỏ sang uint32_t để ghi 2 pixel cùng một lúc (tăng tốc gấp đôi)
    uint32_t *buf32 = (uint32_t *)frame_buffer;
    
    // Gộp 2 pixel 16-bit thành 1 từ 32-bit
    uint32_t color_32bit = ((uint32_t)color_16bit << 16) | color_16bit;
    
    // Số lượng phần tử 32-bit cần ghi (bằng tổng số byte chia cho 4)
    uint32_t total_words = FRAME_BUFFER_SIZE / 2;
    
    // Vòng lặp đổ màu siêu tốc vào RAM
    for (uint32_t i = 0; i < total_words; i++) {
        buf32[i] = color_32bit;
    }
}
/**
 * Nạp dữ liệu ảnh RGB565 vào Frame Buffer tại tọa độ chỉ định
 * @param img_ptr Con trỏ trỏ tới mảng dữ liệu ảnh (từ file .bin)
 * @param img_w   Chiều rộng của bức ảnh
 * @param img_h   Chiều cao của bức ảnh
 * @param dst_x   Tọa độ X muốn đặt ảnh trên màn hình (0 đến TFT_WIDTH - 1)
 * @param dst_y   Tọa độ Y muốn đặt ảnh trên màn hình (0 đến TFT_HEIGHT - 1)
 */
void tft_load_image_to_frame_buffer(const uint8_t *img_ptr, uint16_t img_w, uint16_t img_h, uint16_t dst_x, uint16_t dst_y) {
    // 1. Kiểm tra giới hạn để tránh tràn bộ đệm (Gây treo chip / HardFault)
    if (dst_x >= TFT_WIDTH || dst_y >= TFT_HEIGHT) return;
    
    // Nếu ảnh bị tràn ra ngoài biên màn hình, ta giới hạn lại vùng vẽ
    uint16_t draw_w = (dst_x + img_w > TFT_WIDTH)  ? (TFT_WIDTH - dst_x)  : img_w;
    uint16_t draw_h = (dst_y + img_h > TFT_HEIGHT) ? (TFT_HEIGHT - dst_y) : img_h;

    // 2. Ép kiểu con trỏ sang uint16_t* để quản lý theo từng pixel (2 byte)
    uint16_t *fb_p = (uint16_t *)frame_buffer;
    const uint16_t *img_p = (const uint16_t *)img_ptr;

    // Tính toán số lượng byte của một dòng ảnh cần sao chép
    uint32_t bytes_to_copy = draw_w * 2; 

    // 3. Sao chép từng dòng ảnh vào vị trí tương ứng trên Frame Buffer
    for (uint16_t row = 0; row < draw_h; row++) {
        // Địa chỉ đích trên frame_buffer của dòng hiện tại
        uint32_t fb_index = (dst_y + row) * TFT_WIDTH + dst_x;
        
        // Địa chỉ nguồn trên mảng ảnh của dòng hiện tại
        uint32_t img_index = row * img_w;

        // Sao chép nguyên một dòng dữ liệu bằng hàm tối ưu phần cứng của C
        //memcpy(&fb_p[fb_index], &img_p[img_index], bytes_to_copy);
        for(uint16_t col = 0; col < draw_w; col+=2) {
            fb_p[fb_index + col+1] = img_p[img_index + col];
            fb_p[fb_index + col] = img_p[img_index + col + 1];
        }
    }
}