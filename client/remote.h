#ifndef CLIENT_REMOTE_H
#define CLIENT_REMOTE_H

#include <stddef.h>

#define FOUND_MAX 256

/**
 * @file client/remote.h
 * @brief Giao tiếp mạng của controller: quét thiết bị (UDP) và gửi lệnh (TCP).
 */

/** Một thiết bị tìm thấy khi quét. */
struct found_dev {
    char id[9];
    char type[16];
    char ip[64];
    int  port;
};

/**
 * @brief Quét thiết bị: broadcast UDP "SCAN <app_id>" rồi gom các phản hồi
 *        "DEVICE <id> <loại> <cổng>" trong khoảng 2 giây (bỏ trùng theo id+cổng).
 * @param broadcast_ip địa chỉ broadcast, vd "255.255.255.255" (dùng 127.0.0.1 khi thử trên một máy)
 * @param appid        App ID của controller
 * @param out          mảng nhận kết quả
 * @param max          sức chứa của `out`
 * @return số thiết bị tìm thấy, hoặc -1 nếu không mở được socket
 */
int scan_devices(const char *broadcast_ip, const char *appid,
                 struct found_dev *out, int max);

/**
 * @brief Gửi MỘT lệnh qua TCP: mở kết nối, gửi 1 dòng, đọc 1 dòng phản hồi, đóng.
 *        (Giao thức dùng "một kết nối cho mỗi lệnh".)
 * @param req  dòng lệnh, không kèm "\r\n"
 * @param resp nhận phần nội dung phản hồi (đã bỏ mã số đầu dòng)
 * @return mã phản hồi (100, 401, 402...) hoặc -1 nếu lỗi kết nối / gửi / quá 3 giây không có trả lời
 */
int tcp_request(const char *ip, int port, const char *req,
                char *resp, size_t rsz);

/**
 * @brief Ghép lệnh theo thứ tự server yêu cầu: "VERB <dev> <token> [tham số]".
 *        Ví dụ rest="POWER ON" -> "POWER 84b4ba4b <token> ON".
 * @return độ dài chuỗi đã ghi
 */
size_t cmd_join(char *dst, size_t sz, const char *devid,
                const char *token, const char *rest);

/**
 * @brief Lấy giá trị của một khóa `key=value` trong chuỗi thông tin (INFO).
 *        Ví dụ: info_get("FAN power=ON mode=AUTO running=1", "mode", out, sz) -> out="AUTO".
 * @param key tên khóa, không kèm dấu '='; chỉ khớp nguyên từ (key "temp" không khớp "tempo=...")
 * @return 1 nếu tìm thấy (giá trị được cắt vừa `sz` byte), 0 nếu không có khóa
 */
int info_get(const char *info, const char *key, char *out, size_t sz);

#endif
