#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <arpa/inet.h>
#include <sys/select.h>
#include <time.h>

#define MAX_CLIENTS 30
#define BUFFER_SIZE 1024

// Cấu trúc lưu trữ trạng thái của từng Client trong phòng chat
typedef struct {
    int fd;          // File descriptor của socket (0 nghĩa là trống)
    int state;       // 0: Chưa xác thực (đang chờ nhập tên), 1: Đã xác thực (được phép chat)
    char id[50];     // Lưu trữ client_name sau khi đăng nhập thành công
} ClientState;

int main(int argc, char *argv[]) {
    if (argc != 2) {
        printf("Sử dụng: %s <Cổng>\n", argv[0]);
        return 1;
    }

    int server_sk = socket(AF_INET, SOCK_STREAM, 0);
    int opt = 1;
    setsockopt(server_sk, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt)); // Chống kẹt cổng

    struct sockaddr_in addr;
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = INADDR_ANY;
    addr.sin_port = htons(atoi(argv[1]));

    if (bind(server_sk, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        perror("Lỗi bind");
        return 1;
    }

    listen(server_sk, 5);
    printf("[Chat Server] Đang mở phòng chat tại cổng %s...\n", argv[1]);

    // Khởi tạo mảng quản lý các Client
    ClientState clients[MAX_CLIENTS];
    for (int i = 0; i < MAX_CLIENTS; i++) {
        clients[i].fd = 0;
        clients[i].state = 0;
    }

    fd_set readfds;
    int max_sd;

    while (1) {
        FD_ZERO(&readfds);
        FD_SET(server_sk, &readfds);
        max_sd = server_sk;

        // Đưa các client đang hoạt động vào tập hợp theo dõi
        for (int i = 0; i < MAX_CLIENTS; i++) {
            if (clients[i].fd > 0) {
                FD_SET(clients[i].fd, &readfds);
            }
            if (clients[i].fd > max_sd) {
                max_sd = clients[i].fd;
            }
        }

        // Chờ sự kiện (Có người mới vào HOẶC có người gửi tin nhắn)
        int activity = select(max_sd + 1, &readfds, NULL, NULL, NULL);
        if (activity < 0) {
            perror("Lỗi select");
            continue;
        }

        // 1. XỬ LÝ KHI CÓ CLIENT MỚI KẾT NỐI
        if (FD_ISSET(server_sk, &readfds)) {
            struct sockaddr_in client_addr;
            socklen_t len = sizeof(client_addr);
            int new_socket = accept(server_sk, (struct sockaddr *)&client_addr, &len);

            printf("[Hệ thống] Có kết nối mới từ %s:%d\n", inet_ntoa(client_addr.sin_addr), ntohs(client_addr.sin_port));

            // Yêu cầu nhập tên theo đúng cú pháp
            char *welcome = "Vui long dang nhap theo cu phap: client_id: <ten_viet_lien>\n";
            send(new_socket, welcome, strlen(welcome), 0);

            // Lưu client mới vào khe trống
            for (int i = 0; i < MAX_CLIENTS; i++) {
                if (clients[i].fd == 0) {
                    clients[i].fd = new_socket;
                    clients[i].state = 0; // Trạng thái 0: Chưa xác thực
                    break;
                }
            }
        }

        // 2. XỬ LÝ DỮ LIỆU TỪ CÁC CLIENT ĐANG TRONG PHÒNG
        for (int i = 0; i < MAX_CLIENTS; i++) {
            int sd = clients[i].fd;

            if (sd > 0 && FD_ISSET(sd, &readfds)) {
                char buffer[BUFFER_SIZE];
                int valread = recv(sd, buffer, sizeof(buffer) - 1, 0);

                if (valread <= 0) {
                    // Client ngắt kết nối (Rút dây mạng, tắt terminal)
                    printf("[Hệ thống] Client %s đã rời phòng.\n", clients[i].state == 1 ? clients[i].id : "(Chưa xác thực)");
                    close(sd);
                    clients[i].fd = 0;
                } else {
                    buffer[valread] = '\0';
                    buffer[strcspn(buffer, "\r\n")] = 0; // Xóa ký tự Enter thừa ở cuối

                    if (strlen(buffer) == 0) continue;

                    // TRƯỜNG HỢP A: Client chưa xác thực (Bắt buộc phải check cú pháp)
                    if (clients[i].state == 0) {
                        // So sánh 11 ký tự đầu xem có đúng "client_id: " không
                        if (strncmp(buffer, "client_id: ", 11) == 0) {
                            char *name = buffer + 11; // Lấy phần tên phía sau
                            
                            // Đề bài yêu cầu: "xâu ký tự viết liền" -> Kiểm tra khoảng trắng
                            if (strchr(name, ' ') != NULL) {
                                char *err = "Loi: Ten khong duoc chua khoang trang. Vui long nhap lai:\n";
                                send(sd, err, strlen(err), 0);
                            } else {
                                // Hợp lệ -> Chuyển trạng thái sang 1
                                strcpy(clients[i].id, name);
                                clients[i].state = 1;
                                
                                char *success = "Dang nhap thanh cong! Ban da vao phong chat.\n";
                                send(sd, success, strlen(success), 0);
                                printf("[Hệ thống] '%s' đã gia nhập phòng chat.\n", name);
                            }
                        } else {
                            // Nhập sai cú pháp
                            char *err = "Sai cu phap! Vui long nhap dung: client_id: <ten_viet_lien>\n";
                            send(sd, err, strlen(err), 0);
                        }
                    } 
                    // TRƯỜNG HỢP B: Client đã xác thực -> Phát thanh (Broadcast) tin nhắn
                    else {
                        // 1. Lấy và format thời gian thực
                        time_t t = time(NULL);
                        struct tm *tm_info = localtime(&t);
                        char time_str[30];
                        // %I: 12-hour format, %p: AM/PM
                        strftime(time_str, sizeof(time_str), "%Y/%m/%d %I:%M:%S%p", tm_info);

                        // 2. Đóng gói tin nhắn theo chuẩn: YYYY/MM/DD HH:MM:SS AM/PM id: message
                        char broadcast_msg[BUFFER_SIZE + 100];
                        sprintf(broadcast_msg, "%s %s: %s\n", time_str, clients[i].id, buffer);

                        // In log ra server để theo dõi
                        printf("[Chat] %s", broadcast_msg); 

                        // 3. Vòng lặp phát thanh (Chỉ gửi cho những người ĐÃ XÁC THỰC và KHÁC NGƯỜI GỬI)
                        for (int j = 0; j < MAX_CLIENTS; j++) {
                            if (clients[j].fd > 0 && clients[j].state == 1 && j != i) {
                                send(clients[j].fd, broadcast_msg, strlen(broadcast_msg), 0);
                            }
                        }
                    }
                }
            }
        }
    }
    return 0;
}