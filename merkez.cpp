#include <iostream>
#include <fstream>
#include <string>
#include <vector>
#include <iomanip>
#include <chrono>
#include <cstring>
#include <fcntl.h>
#include <termios.h>
#include <unistd.h>
#include <algorithm>

const std::string SERIAL_PORT = "/dev/ttyUSB0";
const std::string CSV_FILE = "telemetry_log.csv";

// Qəbul ediləcək cihazların ID siyahısı
const std::vector<uint8_t> VALID_IDS = {17, 19, 23};

// ════════════════════════════════════════════════════════════
//  36 Baytlıq Binar Paket Formatı 
// ════════════════════════════════════════════════════════════
#pragma pack(push, 1)
struct BinaryTelemetry {
    uint8_t  header;       // 1 bayt: Paket başlanğıcı (Sender ID olaraq istifadə edilir)
    
    int16_t  qw;
    int16_t  qx;
    int16_t  qy;
    int16_t  qz;
    
    int16_t  bme_temp;
    uint16_t bme_hum;
    float    bme_pres;
    
    int16_t  aht_temp;
    uint16_t aht_hum;
    
    int16_t  altitude;
    
    int32_t  gps_lat;
    int32_t  gps_lon;
    int16_t  gps_alt;
    uint8_t  gps_fix;
    
    uint16_t crc;          // 2 bayt: CRC16 Çeksum
};
#pragma pack(pop)

// ════════════════════════════════════════════════════════════
//  CRC16-CCITT Yoxlanış Alqoritmi
// ════════════════════════════════════════════════════════════
uint16_t calculate_crc16(const uint8_t* data, uint16_t length) {
    uint16_t crc = 0xFFFF;
    while (length--) {
        crc ^= (uint16_t)(*data++) << 8;
        for (int i = 0; i < 8; i++) {
            if (crc & 0x8000) crc = (crc << 1) ^ 0x1021;
            else crc = (crc << 1);
        }
    }
    return crc;
}

std::string get_current_timestamp() {
    auto now = std::chrono::system_clock::now();
    auto in_time_t = std::chrono::system_clock::to_time_t(now);
    std::stringstream ss;
    ss << std::put_time(std::localtime(&in_time_t), "%Y-%m-%d %H:%M:%S");
    return ss.str();
}

// Gələn baytın qeydiyyatda olan ID-lərdən biri olub-olmadığını yoxlayır
bool isValidID(uint8_t id) {
    return std::find(VALID_IDS.begin(), VALID_IDS.end(), id) != VALID_IDS.end();
}

int main(int argc, char* argv[]) {
    std::string port = SERIAL_PORT;
    if (argc > 1) port = argv[1];

    int serial_port = open(port.c_str(), O_RDWR | O_NOCTTY | O_NDELAY);
    if (serial_port < 0) {
        std::cerr << "[SƏHV] Port açıla bilmədi: " << port << std::endl;
        return 1;
    }
    fcntl(serial_port, F_SETFL, 0); 

    struct termios tty;
    if(tcgetattr(serial_port, &tty) != 0) return 1;

    cfsetispeed(&tty, B115200);
    cfsetospeed(&tty, B115200);

    tty.c_cflag &= ~PARENB;
    tty.c_cflag &= ~CSTOPB;
    tty.c_cflag &= ~CSIZE;
    tty.c_cflag |= CS8;
    tty.c_cflag &= ~CRTSCTS;
    tty.c_cflag |= CREAD | CLOCAL;
    tty.c_lflag &= ~(ICANON | ECHO | ECHOE | ECHONL | ISIG);
    tty.c_iflag &= ~(IXON | IXOFF | IXANY | IGNBRK | BRKINT | PARMRK | ISTRIP | INLCR | IGNCR | ICRNL);
    tty.c_oflag &= ~OPOST;

    tty.c_cc[VMIN] = 1;
    tty.c_cc[VTIME] = 0;

    tcflush(serial_port, TCIFLUSH);
    if (tcsetattr(serial_port, TCSANOW, &tty) != 0) return 1;

    // CSV Yoxlanışı və Yaradılması (Sender_ID əlavə edilib)
    std::ifstream check_file(CSV_FILE);
    bool file_exists = check_file.good();
    check_file.close();
    if (!file_exists) {
        std::ofstream create_file(CSV_FILE);
        create_file << "Timestamp,Sender_ID,Quat_W,Quat_X,Quat_Y,Quat_Z,BME_Temp,BME_Hum,BME_Pres,AHT_Temp,AHT_Hum,Altitude,GPS_Lat,GPS_Lon,GPS_Alt,GPS_Fix\n";
        create_file.close();
    }

    std::cout << "[*] MULTİ-NODE YER STANSİYASI AKTİVDİR: " << port << " @ 115200 baud\n";
    std::cout << "[*] Dinlənilən ID-lər: 17, 19, 23\n" << std::endl;

    std::vector<uint8_t> rx_buffer;
    uint8_t ch;
    int corrupt_packets = 0;

    while (true) {
        int n = read(serial_port, &ch, 1);
        if (n > 0) {
            rx_buffer.push_back(ch);

            // Paket ölçüsü tamamlandığında (36 Bayt)
            if (rx_buffer.size() >= 36) {
                
                // 1. Sliding Window: Əgər ilk bayt (17, 19 və ya 23) deyilsə, təkcə onu sil və sürüşdür
                while (!rx_buffer.empty() && !isValidID(rx_buffer[0])) {
                    rx_buffer.erase(rx_buffer.begin());
                }

                // Sürüşdürmədən sonra hələ də əlimizdə tam paket varsa, emal et
                if (rx_buffer.size() >= 36) {
                    BinaryTelemetry pkt;
                    std::memcpy(&pkt, rx_buffer.data(), sizeof(BinaryTelemetry));

                    // 2. CRC16 Yoxlanışı (Son 2 bayt xaric edilərək hesablanır)
                    uint16_t calculated_crc = calculate_crc16(rx_buffer.data(), sizeof(BinaryTelemetry) - 2);

                    if (calculated_crc == pkt.crc) {
                        // PAKET TƏMİZDİR! 
                        int sender_id = pkt.header; // Paketin kimdən gəldiyi
                        
                        float qw = pkt.qw / 30000.0f;
                        float qx = pkt.qx / 30000.0f;
                        float qy = pkt.qy / 30000.0f;
                        float qz = pkt.qz / 30000.0f;
                        
                        float bme_temp = pkt.bme_temp / 100.0f;
                        float bme_hum  = pkt.bme_hum / 100.0f;
                        float bme_pres = pkt.bme_pres;
                        
                        float aht_temp = pkt.aht_temp / 100.0f;
                        float aht_hum  = pkt.aht_hum / 100.0f;
                        
                        float altitude = pkt.altitude / 10.0f;
                        
                        float gps_lat  = pkt.gps_lat / 10000000.0f;
                        float gps_lon  = pkt.gps_lon / 10000000.0f;
                        float gps_alt  = pkt.gps_alt / 10.0f;
                        
                        std::string fix_status = (pkt.gps_fix == 1) ? "BƏLİ" : "XEYR";
                        std::string timestamp = get_current_timestamp();

                        // Ekrana yazdırma (Xüsusi olaraq Göndərən ID-ni vurğulayırıq)
                        std::cout << "\n========================================================\n";
                        std::cout << " BİnAR PAKET [" << timestamp << "] | CİHAZ ID: " << sender_id << " (UĞURLU)\n";
                        std::cout << "========================================================\n";
                        std::cout << std::fixed << std::setprecision(4);
                        std::cout << " Yönəlim     : W:" << qw << " X:" << qx << " Y:" << qy << " Z:" << qz << "\n";
                        std::cout << std::setprecision(2);
                        std::cout << " BME280      : " << bme_temp << "°C | " << bme_hum << "% | " << bme_pres << " hPa\n";
                        std::cout << " AHT20       : " << aht_temp << "°C | " << aht_hum << "%\n";
                        std::cout << std::setprecision(1);
                        std::cout << " Hündürlük   : " << altitude << " m\n";
                        std::cout << std::setprecision(6);
                        std::cout << " GPS         : Lat: " << gps_lat << " | Lon: " << gps_lon << " | Alt: " << gps_alt << "m (Fix: " << fix_status << ")\n";
                        std::cout << "========================================================\n";

                        // CSV Qeydi
                        std::ofstream log_file(CSV_FILE, std::ios_base::app);
                        log_file << timestamp << "," << sender_id << ","
                                 << qw << "," << qx << "," << qy << "," << qz << ","
                                 << bme_temp << "," << bme_hum << "," << bme_pres << ","
                                 << aht_temp << "," << aht_hum << "," << altitude << ","
                                 << gps_lat << "," << gps_lon << "," << gps_alt << "," << (int)pkt.gps_fix << "\n";
                        log_file.close();

                        // Uğurlu oxumadan sonra buffer-dan 36 baytı sil
                        rx_buffer.erase(rx_buffer.begin(), rx_buffer.begin() + 36);
                    } else {
                        // PAKET POZULUB! CRC səhvi. Yalnızca 1 bayt sürüşdürüb yenidən axtarırıq
                        corrupt_packets++;
                        std::cerr << "\r[DİQQƏT] Data itkisi (Xətalı CRC). Sürüşmə baş verdi... Toplam xəta: " << corrupt_packets << std::flush;
                        rx_buffer.erase(rx_buffer.begin());
                    }
                }
            }
        }
    }

    close(serial_port);
    return 0;
}