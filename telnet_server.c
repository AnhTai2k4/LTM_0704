#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <arpa/inet.h>
#include <sys/select.h>

#define MAX_CLIENTS 30
#define BUFFER_SIZE 1024

// Cấu trúc quản lý trạng thái Client
typedef struct {
    int fd;         // File descriptor của socket
    int state;      // 0: Chưa đăng nhập, 1: Đã đăng nhập (sẵn sàng nhận lệnh)
} ClientState;

// Hàm kiểm tra tài khoản từ file db.txt
int check_auth(const char *user, const char *pass) {
    FILE *f = fopen("db.txt", "r");
    if (f == NULL) {
        perror("Không tìm thấy file db.txt");
        return 0; // Trả về 0 (Thất bại)
    }

    char line[256];
    char db_user[100], db_pass[100];
    
    // Đọc từng dòng trong file
    while (fgets(line, sizeof(line), f)) {
        // Tách user và pass từ dòng hiện tại
        if (sscanf(line, "%s %s", db_user, db_pass) == 2) {
            if (strcmp(user, db_user) == 0 && strcmp(pass, db_pass) == 0) {
                fclose(f);
                return 1; // Hợp lệ
            }
        }
    }
    fclose(f);
    return 0; // Không khớp
}

int main(int argc, char *argv[]) {
    if (argc != 2) {
        printf("Sử dụng: %s <Cổng>\n", argv[0]);
        return 1;
    }

    int server_sk = socket(AF_INET, SOCK_STREAM, 0);
    int opt = 1;
    setsockopt(server_sk, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));

    struct sockaddr_in addr;
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = INADDR_ANY;
    addr.sin_port = htons(atoi(argv[1]));

    if (bind(server_sk, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        perror("Lỗi bind");
        return 1;
    }

    listen(server_sk, 5);
    printf("[Telnet Server] Đang lắng nghe tại cổng %s...\n", argv[1]);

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

        for (int i = 0; i < MAX_CLIENTS; i++) {
            if (clients[i].fd > 0) {
                FD_SET(clients[i].fd, &readfds);
            }
            if (clients[i].fd > max_sd) {
                max_sd = clients[i].fd;
            }
        }

        int activity = select(max_sd + 1, &readfds, NULL, NULL, NULL);
        if (activity < 0) {
            perror("Lỗi select");
            continue;
        }

        // 1. CÓ CLIENT MỚI KẾT NỐI
        if (FD_ISSET(server_sk, &readfds)) {
            struct sockaddr_in client_addr;
            socklen_t len = sizeof(client_addr);
            int new_socket = accept(server_sk, (struct sockaddr *)&client_addr, &len);

            printf("[Hệ thống] Telnet Client %s:%d vừa kết nối.\n", inet_ntoa(client_addr.sin_addr), ntohs(client_addr.sin_port));

            // Gửi yêu cầu đăng nhập
            char *msg = "Vui long dang nhap theo cu phap: <user> <pass>\nVD: admin admin\n> ";
            send(new_socket, msg, strlen(msg), 0);

            for (int i = 0; i < MAX_CLIENTS; i++) {
                if (clients[i].fd == 0) {
                    clients[i].fd = new_socket;
                    clients[i].state = 0; // Bắt đầu ở trạng thái chờ đăng nhập
                    break;
                }
            }
        }

        // 2. XỬ LÝ DỮ LIỆU TỪ CLIENT ĐÃ KẾT NỐI
        for (int i = 0; i < MAX_CLIENTS; i++) {
            int sd = clients[i].fd;

            if (sd > 0 && FD_ISSET(sd, &readfds)) {
                char buffer[BUFFER_SIZE];
                int valread = recv(sd, buffer, sizeof(buffer) - 1, 0);

                if (valread <= 0) {
                    printf("[Hệ thống] Client (FD: %d) ngắt kết nối.\n", sd);
                    close(sd);
                    clients[i].fd = 0;
                } else {
                    buffer[valread] = '\0';
                    buffer[strcspn(buffer, "\r\n")] = 0; // Xóa Enter thừa

                    if (strlen(buffer) == 0) continue;

                    // TRƯỜNG HỢP A: Client đang ở bước Đăng nhập (State = 0)
                    if (clients[i].state == 0) {
                        char user[100] = {0}, pass[100] = {0};
                        
                        // Tách chuỗi client gửi thành 2 biến user và pass
                        if (sscanf(buffer, "%s %s", user, pass) == 2) {
                            if (check_auth(user, pass)) {
                                clients[i].state = 1; // Xác thực thành công
                                char *success_msg = "Dang nhap thanh cong! Ban dang o che do nhap lenh.\n$ ";
                                send(sd, success_msg, strlen(success_msg), 0);
                                printf("[Log] Client (FD: %d) dang nhap thanh cong voi tai khoan '%s'.\n", sd, user);
                            } else {
                                char *err_msg = "Sai tai khoan hoac mat khau. Vui long thu lai:\n> ";
                                send(sd, err_msg, strlen(err_msg), 0);
                            }
                        } else {
                            char *err_msg = "Sai cu phap. Vui long nhap: <user> <pass>\n> ";
                            send(sd, err_msg, strlen(err_msg), 0);
                        }
                    } 
                    // TRƯỜNG HỢP B: Client đã đăng nhập, xử lý Lệnh điều khiển (State = 1)
                    else if (clients[i].state == 1) {
                        printf("[Log] Thuc thi lenh '%s' tu Client (FD: %d)\n", buffer, sd);

                        // Tạo tên file out động để tránh đụng độ giữa các client (VD: out_4.txt)
                        char out_file[64];
                        sprintf(out_file, "out_%d.txt", sd);

                        // Ghép lệnh system: "<lệnh_client_gửi> > out_4.txt"
                        char sys_cmd[BUFFER_SIZE + 100];
                        
                        // Nếu chạy trên WSL (Linux), lệnh "dir" thường được map thành "ls". 
                        // Dùng 2>&1 để bắt cả lỗi (stderr) vào file out.txt
                        sprintf(sys_cmd, "%s > %s 2>&1", buffer, out_file);
                        
                        // Yêu cầu hệ điều hành thực thi lệnh
                        system(sys_cmd);

                        // Mở file out để đọc kết quả gửi về cho client
                        FILE *f_out = fopen(out_file, "r");
                        if (f_out) {
                            char file_buf[BUFFER_SIZE];
                            int bytes_read;
                            // Đọc và gửi theo từng chunk cho đến hết file
                            while ((bytes_read = fread(file_buf, 1, sizeof(file_buf), f_out)) > 0) {
                                send(sd, file_buf, bytes_read, 0);
                            }
                            fclose(f_out);
                            // Xóa file tạm đi cho sạch sẽ bộ nhớ
                            remove(out_file);
                        } else {
                            char *err_exec = "Loi: Khong the doc ket qua thuc thi.\n";
                            send(sd, err_exec, strlen(err_exec), 0);
                        }
                        
                        // Gửi lại dấu nhắc lệnh cho lần tiếp theo
                        char *prompt = "\n$ ";
                        send(sd, prompt, strlen(prompt), 0);
                    }
                }
            }
        }
    }
    return 0;
}