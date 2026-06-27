#include <iostream>
#include <fcntl.h>
#include <termios.h>
#include <unistd.h>
#include <cstdint>
#include <csignal>
#include <atomic>
#include <iomanip>

static std::atomic<bool> running(true);
void on_signal(int) { running = false; }

int main(int argc, char* argv[]) {
    if (argc < 2) {
        std::cout << "Istifade: sudo ./test_recv /dev/ttyUSB0 [baud]\n"
                  << "  baud: 9600 / 57600 / 115200  (default: 115200)\n";
        return 1;
    }
    std::signal(SIGINT, on_signal);

    int baud_val = (argc >= 3) ? std::stoi(argv[2]) : 115200;
    speed_t baud = B115200;
    if      (baud_val == 57600) baud = B57600;
    else if (baud_val == 9600)  baud = B9600;
    else if (baud_val == 38400) baud = B38400;

    int fd = open(argv[1], O_RDONLY | O_NOCTTY | O_NONBLOCK);
    if (fd < 0) { perror("open"); return 1; }

    struct termios opt;
    tcgetattr(fd, &opt);
    cfmakeraw(&opt);
    cfsetispeed(&opt, baud);
    cfsetospeed(&opt, baud);
    opt.c_cflag |=  (CLOCAL | CREAD);
    opt.c_cflag &= ~CRTSCTS;
    opt.c_cc[VMIN] = 0; opt.c_cc[VTIME] = 0;
    tcsetattr(fd, TCSANOW, &opt);
    tcflush(fd, TCIFLUSH);

    std::cout << "=== XAM ALICI  " << argv[1]
              << "  @" << baud_val << " baud ===\n"
              << "Ctrl+C ile cix.\n\n";

    uint8_t buf[256];
    uint64_t total = 0;
    int col = 0;

    while (running) {
        fd_set fds; struct timeval tv;
        FD_ZERO(&fds); FD_SET(fd, &fds);
        tv.tv_sec = 0; tv.tv_usec = 100000;
        if (select(fd + 1, &fds, NULL, NULL, &tv) <= 0) continue;

        int n = read(fd, buf, sizeof(buf));
        if (n <= 0) continue;

        total += n;
        for (int i = 0; i < n; i++) {
            if (col == 0)
                std::cout << std::hex << std::setw(6) << std::setfill('0')
                          << (total - n + i) << "  ";    // ofset

            std::cout << std::hex << std::setw(2) << std::setfill('0')
                      << (int)buf[i] << " ";
            col++;

            if (col == 16) {
                std::cout << " |";
                for (int j = i - 15; j <= i; j++) {
                    char c = (char)buf[j];
                    std::cout << ((c >= 0x20 && c < 0x7F) ? c : '.');
                }
                std::cout << "|\n";
                col = 0;
            }
        }
        std::cout << std::flush;
    }

    // Natamam son sətir
    if (col > 0) {
        for (int i = col; i < 16; i++) std::cout << "   ";
        std::cout << " |";
        // ASCII for partial line not tracked - just close
        std::cout << "|\n";
    }

    std::cout << "\n[CIX]  Cem " << std::dec << total << " bayt\n";
    close(fd);
    return 0;
}
