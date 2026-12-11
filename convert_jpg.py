import os
from PIL import Image

def convert_jpg_to_rgb565_bin(input_path, output_path, resize_dims=None):
    """
    Chuyển đổi file JPG/PNG thành file .bin chứa dữ liệu mã màu RGB565 Big Endian.
    
    :param input_path: Đường dẫn tới file ảnh gốc (JPG/PNG)
    :param output_path: Đường dẫn file .bin đầu ra
    :param resize_dims: Tuple (width, height) nếu muốn đổi kích thước ảnh, ví dụ: (120, 120)
    """
    try:
        # 1. Mở file ảnh
        img = Image.open(input_path)
        
        # 2. Đổi kích thước ảnh nếu có yêu cầu
        if resize_dims:
            img = img.resize(resize_dims, Image.Resampling.LANCZOS)
            print(f"Đã resize ảnh về kích thước: {resize_dims[0]}x{resize_dims[1]}")
        
        width, height = img.size
        
        # Đảm bảo chiều rộng là số chẵn để tổng số byte chia hết cho 4 (Tối ưu cho DMA 32-bit của Pico)
        if width % 2 != 0:
            print("CẢNH BÁO: Chiều rộng ảnh là số lẻ! Nên đổi sang số chẵn để DMA không bị lỗi.")

        # 3. Chuyển đổi ảnh sang hệ màu RGB (nếu ảnh gốc là PNG có kênh Alpha suốt)
        img = img.convert("RGB")
        
        # 4. Mở file nhị phân để ghi dữ liệu pixel
        with open(output_path, "wb") as bin_file:
            for y in range(height):
                for x in range(width):
                    # Lấy giá trị màu R, G, B (0-255) của từng pixel
                    r, g, b = img.getpixel((x, y))
                    
                    # Nén từ 8-bit về định dạng RGB565 (5 bit R, 6 bit G, 5 bit B)
                    r_5bit = (r >> 3) & 0x1F
                    g_6bit = (g >> 2) & 0x3F
                    b_5bit = (b >> 3) & 0x1F
                    
                    rgb565 = (r_5bit << 11) | (g_6bit << 5) | b_5bit
                    
                    # Chuyển thành định dạng Big Endian (Màn hình đọc byte cao trước)
                    # Tách thành 2 byte đơn lẻ: byte cao và byte thấp
                    high_byte = (rgb565 >> 8) & 0xFF
                    low_byte = rgb565 & 0xFF
                    
                    # Ghi 2 byte này trực tiếp vào file .bin
                    # bin_file.write(bytes([high_byte, low_byte]))
                    bin_file.write(bytes([low_byte, high_byte]))
                    
        print(f"Thành công! File nhị phân đã được lưu tại: {output_path}")
        print(f"Thông tin ảnh để cấu hình trong code C: Width = {width}, Height = {height}")
        print(f"Tổng dung lượng file: {os.path.getsize(output_path)} bytes")

    except Exception as e:
        print(f"Có lỗi xảy ra: {e}")

# --- CẤH SỬ DỤNG ---
if __name__ == "__main__":
    # Tên file ảnh gốc của bạn trên máy tính
    input_image = "logo3.jpg" 
    # Tên file .bin muốn xuất ra để nạp vào Pico SDK
    output_bin = "logo3.bin"  
    
    # Cấu hình đổi kích thước (Ví dụ: ép về đúng 240x240 pixel của màn hình ST7789)
    # Nếu không muốn thay đổi kích thước ảnh gốc, hãy đặt thành: None
    target_size = (160, 144) 
    
    convert_jpg_to_rgb565_bin(input_image, output_bin, resize_dims=target_size)