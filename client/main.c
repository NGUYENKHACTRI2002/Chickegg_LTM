/**
 * @file client/main.c
 * @brief `controller` - chương trình dòng lệnh điều khiển chuồng gà (client).
 *
 * Menu chính: 1 Quản lý chuồng | 2 Quét thiết bị | 3 Điều khiển thiết bị | 4 Tổng quan chuồng.
 * Mỗi lệnh gửi tới thiết bị là một kết nối TCP riêng (xem tcp_request).
 *
 * Cách chạy:  ./controller [thư_mục_dữ_liệu=data] [địa_chỉ_broadcast=255.255.255.255]
 */
#include "client/remote.h"
#include "client/store.h"

#include "common/proto.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/**
 * Token đăng nhập của một thiết bị, CHỈ giữ trong RAM (thoát chương trình là
 * mất, phải CONNECT lại). Mỗi thiết bị có tối đa một mục.
 */
struct tkn {
    char dev_id[9];
    char ip[IP_MAX + 1];
    int  port;
    char token[TOKEN_HEX + 1];
    int  used;
};
static struct tkn tokens[CDEV_MAX];
static int ntokens;

static const char *g_dir = "data";
static char g_bcast[IP_MAX + 1] = "255.255.255.255";


/**
 * @brief Đọc một dòng từ bàn phím và cắt bỏ '\n' ở cuối.
 * @return độ dài dòng (có thể 0 nếu chỉ bấm Enter), hoặc -1 khi hết dữ liệu (EOF / Ctrl-D)
 */
static int read_line(char *buf, size_t sz)
{
    if (fgets(buf, (int)sz, stdin) == NULL)
        return -1;
    size_t n = strlen(buf);
    if (n && buf[n - 1] == '\n')
        buf[--n] = '\0';
    return (int)n;
}

/** Tìm token đang giữ cho thiết bị; NULL nếu chưa CONNECT. */
static struct tkn *tkn_for(const char *dev_id)
{
    int i;
    for (i = 0; i < ntokens; i++)
        if (strcmp(tokens[i].dev_id, dev_id) == 0)
            return &tokens[i];
    return NULL;
}

/** Lưu (hoặc cập nhật) token + địa chỉ của thiết bị sau khi CONNECT thành công. */
static void tkn_set(const char *dev_id, const char *ip, int port,
                    const char *token)
{
    struct tkn *t = tkn_for(dev_id);
    if (t == NULL && ntokens < CDEV_MAX) {
        t = &tokens[ntokens++];
        strncpy(t->dev_id, dev_id, 8);
        t->dev_id[8] = '\0';
        t->used = 1;
    }
    if (t) {
        strncpy(t->ip, ip, IP_MAX);
        t->ip[IP_MAX] = '\0';
        t->port = port;
        strncpy(t->token, token, TOKEN_HEX);
        t->token[TOKEN_HEX] = '\0';
    }
}

/** Đổi mã lỗi của giao thức (hoặc -1) thành câu tiếng Việt cho người dùng. */
static const char *err_vi(int code)
{
    switch (code) {
    case -1:  return "lỗi kết nối / hết thời gian chờ";
    case 400: return "cú pháp sai (400)";
    case 401: return "sai mật khẩu (401)";
    case 402: return "token hết hạn, hãy kết nối lại (402)";
    case 404: return "không tìm thấy thiết bị (404)";
    case 405: return "thao tác không hỗ trợ cho loại thiết bị này (405)";
    case 406: return "giá trị không hợp lệ (406)";
    case 407: return "thiết bị đang tắt nguồn (407)";
    case 413: return "dòng quá dài (413)";
    default:  return "lỗi không xác định";
    }
}

/** Menu "Quản lý chuồng": thêm / sửa / xóa chuồng; mỗi thay đổi được lưu ngay xuống đĩa. */
static void menu_coops(struct store *s)
{
    for (;;) {
        printf("\n-- Quản lý chuồng --\n");
        int i;
        for (i = 0; i < s->ncoops; i++) {
            struct coop *c = &s->coops[i];
            int nd = 0, j;
            for (j = 0; j < s->ndevs; j++)
                if (s->devs[j].coop_id == c->id)
                    nd++;
            printf("  %d. Chuồng #%d: %s (gà=%d, tb=%d) %s\n", i + 1, c->id,
                   c->name, c->count, nd, c->note);
        }
        printf("Chọn: 1-thêm, 2-sửa, 3-xóa, 0-quay lại\n");
        char buf[128];
        if (read_line(buf, sizeof buf) < 0)
            return;
        switch (buf[0]) {
        case '0':
            return;
        case '1': {
            struct coop c;
            memset(&c, 0, sizeof c);
            printf("Tên chuồng: ");
            char b2[256];
            if (read_line(b2, sizeof b2) < 0)
                return;
            if (strchr(b2, '|')) { printf("Không được chứa '|'.\n"); break; }
            strncpy(c.name, b2, COOP_NAME_MAX);
            c.name[COOP_NAME_MAX] = '\0';
            printf("Số gà: ");
            read_line(buf, sizeof buf);
            c.count = atoi(buf);
            printf("Ghi chú: ");
            read_line(b2, sizeof b2);
            if (strchr(b2, '|')) { printf("Không được chứa '|'.\n"); break; }
            strncpy(c.note, b2, COOP_NOTE_MAX);
            c.note[COOP_NOTE_MAX] = '\0';
            c.id = s->ncoops ? s->coops[s->ncoops - 1].id + 1 : 1;
            if (s->ncoops < COOP_MAX) {
                s->coops[s->ncoops++] = c;
                store_save(g_dir, s);
            }
            break;
        }
        case '2':
        case '3': {
            char choice = buf[0]; /* buf is reused below */
            printf("Số chuồng: ");
            if (read_line(buf, sizeof buf) < 0)
                return;
            int sel = atoi(buf);
            struct coop *c = store_find_coop(s, sel);
            if (!c) { printf("Không có chuồng đó.\n"); break; }
            if (choice == '3') {
                int j;
                for (j = 0; j < s->ndevs; j++)
                    if (s->devs[j].coop_id == c->id)
                        s->devs[j].coop_id = 0;
                int k, m = 0;
                for (k = 0; k < s->ncoops; k++)
                    if (s->coops[k].id != c->id)
                        s->coops[m++] = s->coops[k];
                s->ncoops = m;
                store_save(g_dir, s);
                break;
            }
            char b2[512];
            printf("Tên mới [%s]: ", c->name);
            read_line(b2, sizeof b2);
            if (b2[0] && strchr(b2, '|') == NULL) {
                strncpy(c->name, b2, COOP_NAME_MAX);
                c->name[COOP_NAME_MAX] = '\0';
            }
            printf("Số gà [%d]: ", c->count);
            read_line(buf, sizeof buf);
            if (buf[0])
                c->count = atoi(buf);
            printf("Ghi chú [%s]: ", c->note);
            read_line(b2, sizeof b2);
            if (b2[0] && strchr(b2, '|') == NULL) {
                strncpy(c->note, b2, COOP_NOTE_MAX);
                c->note[COOP_NOTE_MAX] = '\0';
            }
            store_save(g_dir, s);
            break;
        }
        }
    }
}

/**
 * Menu "Quét thiết bị": broadcast SCAN, liệt kê kết quả, rồi cho chọn một
 * thiết bị để THÊM vào chuồng (hoặc XÓA nếu đã thêm trước đó).
 */
static void menu_scan(struct store *s)
{
    struct found_dev found[FOUND_MAX];
    int n = scan_devices(g_bcast, s->appid, found, FOUND_MAX); // g_bcast: 255.255.255.255
    if (n < 0) {
        printf("Không mở được socket quét.\n");
        return;
    }
    if (n == 0) {
        printf("Không tìm thấy thiết bị nào trên mạng.\n");
        return;
    }
    printf("\n-- Kết quả quét --\n");
    int i;
    for (i = 0; i < n; i++) {
        struct cdev *in = store_find_dev(s, found[i].id);
        printf("  %d. %s [%s] %s:%d %s\n", i + 1, found[i].id, found[i].type,
               found[i].ip, found[i].port, in ? "(đã thêm)" : "");
        fflush(stdout);
    }
    printf("Số thiết bị để thêm/xóa (0 = bỏ qua): ");
    char buf[64];
    if (read_line(buf, sizeof buf) < 0)
        return;
    int sel = atoi(buf);
    if (sel < 1 || sel > n)
        return;
    struct found_dev *f = &found[sel - 1];
    struct cdev *in = store_find_dev(s, f->id);
    if (in) {
        /* remove */
        int k, m = 0;
        for (k = 0; k < s->ndevs; k++)
            if (!(strcmp(s->devs[k].dev_id, f->id) == 0 &&
                  s->devs[k].port == f->port))
                s->devs[m++] = s->devs[k];
        s->ndevs = m;
        store_save(g_dir, s);
        printf("Đã xóa thiết bị.\n");
        return;
    }
    printf("Chọn chuồng ID để thêm thiết bị vào (0 = không): ");
    read_line(buf, sizeof buf);
    int cid = atoi(buf);
    if (cid == 0)
        return;
    if (store_find_coop(s, cid) == NULL) {
        printf("Không có chuồng đó.\n");
        return;
    }
    if (s->ndevs >= CDEV_MAX) {
        printf("Quá số thiết bị.\n");
        return;
    }
    struct cdev d;
    memset(&d, 0, sizeof d);
    d.coop_id = cid;
    strncpy(d.dev_id, f->id, 8);
    d.dev_id[8] = '\0';
    strncpy(d.type, f->type, 15);
    strncpy(d.ip, f->ip, IP_MAX);
    d.port = f->port;
    s->devs[s->ndevs++] = d;
    store_save(g_dir, s);
    printf("Đã thêm thiết bị %s vào chuồng %d.\n", f->id, cid);
    /* refresh ip:port of all stored copies too */
    for (i = 0; i < s->ndevs; i++)
        if (strcmp(s->devs[i].dev_id, f->id) == 0) {
            strncpy(s->devs[i].ip, f->ip, IP_MAX);
            s->devs[i].port = f->port;
        }
}

/**
 * Liệt kê thiết bị đã lưu và cho người dùng chọn một.
 * @param[out] out thiết bị được chọn
 * @return 1 nếu đã chọn, 0 nếu không có / chọn 0 / hết dữ liệu
 */
static int pick_dev(struct store *s, struct cdev **out)
{
    if (s->ndevs == 0) {
        printf("Chưa có thiết bị nào. Hãy quét và thêm thiết bị.\n");
        return 0;
    }
    int i;
    for (i = 0; i < s->ndevs; i++) {
        struct cdev *d = &s->devs[i];
        printf("  %d. %s [%s] chuồng=%d %s:%d\n", i + 1, d->dev_id, d->type,
               d->coop_id, d->ip, d->port);
    }
    printf("Chọn thiết bị (0 = quay lại): ");
    char buf[64];
    if (read_line(buf, sizeof buf) < 0)
        return 0;
    int sel = atoi(buf);
    if (sel < 1 || sel > s->ndevs)
        return 0;
    *out = &s->devs[sel - 1];
    return 1;
}

/** CONNECT: hỏi mật khẩu, đăng nhập, nhận và lưu token (giữ trong RAM). */
static void dev_connect(struct cdev *d, struct store *s)
{
    char pass[PASS_MAX + 1];
    printf("Mật khẩu: ");
    if (read_line(pass, sizeof pass) < 0)
        return;
    char req[512], resp[480];
    snprintf(req, sizeof req, "CONNECT %s %s %s", d->dev_id, s->appid, pass);
    int code = tcp_request(d->ip, d->port, req, resp, sizeof resp);
    if (code != 100) {
        printf("Kết nối thất bại: %s\n", err_vi(code));
        return;
    }
    char tok[TOKEN_HEX + 1];
    sscanf(resp, "%32s", tok);
    tkn_set(d->dev_id, d->ip, d->port, tok);
    printf("Kết nối thành công. Token: %s\n", tok);
    printf("Thông tin: %s\n", resp + strlen(tok) + 1);
}

/** PASSWD: đổi mật khẩu. Thành công thì mọi token cũ của thiết bị bị hủy. */
static void dev_change_pass(struct cdev *d)
{
    struct tkn *t = tkn_for(d->dev_id);
    if (!t) { printf("Chưa kết nối. Hãy kết nối trước.\n"); return; }
    char oldp[PASS_MAX + 1], newp[PASS_MAX + 1];
    printf("Mật khẩu cũ: "); read_line(oldp, sizeof oldp);
    printf("Mật khẩu mới (4-32 ký tự, không dấu cách): "); read_line(newp, sizeof newp);
    char req[600], resp[480];
    snprintf(req, sizeof req, "PASSWD %s %s %s %s", d->dev_id, t->token, oldp, newp);
    int code = tcp_request(d->ip, d->port, req, resp, sizeof resp);
    printf("%s\n", code == 110 ? "Đã đổi mật khẩu." : err_vi(code));
}

/** INFO: xem trạng thái hiện tại của thiết bị (cần đã CONNECT). */
static void dev_info(struct cdev *d)
{
    struct tkn *t = tkn_for(d->dev_id);
    if (!t) { printf("Chưa kết nối. Hãy kết nối trước.\n"); return; }
    char req[512], resp[480];
    cmd_join(req, sizeof req, d->dev_id, t->token, "INFO");
    int code = tcp_request(d->ip, d->port, req, resp, sizeof resp);
    if (code == 120)
        printf("Thông tin: %s\n", resp);
    else
        printf("Lỗi: %s\n", err_vi(code));
}

/** POWER: bật hoặc tắt nguồn thiết bị. */
static void dev_power(struct cdev *d)
{
    struct tkn *t = tkn_for(d->dev_id);
    if (!t) { printf("Chưa kết nối. Hãy kết nối trước.\n"); return; }
    printf("Bật hay tắt (ON/OFF)? ");
    char buf[8];
    if (read_line(buf, sizeof buf) < 0)
        return;
    if (strcmp(buf, "ON") != 0 && strcmp(buf, "OFF") != 0) {
        printf("Chỉ chấp nhận ON hoặc OFF.\n");
        return;
    }
    char req[512], resp[480];
    cmd_join(req, sizeof req, d->dev_id, t->token, "POWER ");
    size_t n = strlen(req);
    snprintf(req + n, sizeof req - n, "%s", buf);
    int code = tcp_request(d->ip, d->port, req, resp, sizeof resp);
    printf("%s\n", code == 130 ? "Đã thực hiện." : err_vi(code));
}

/** SET: đổi thông số (tmax, tp1, schedule...) theo loại thiết bị; nhập dạng `k=v k=v`. */
static void dev_set_params(struct cdev *d)
{
    static const char *keys[][4] = {
        {"FEEDER", "w", "schedule", NULL},
        {"DRINKER", "vw", "schedule", NULL},
        {"FAN", "tmax", "tp1", NULL},
        {"HEATER", "tmin", "tp2", NULL},
        {"MIST", "hmin", "hp", "vh"},
        {NULL}
    };
    struct tkn *t = tkn_for(d->dev_id);
    if (!t) { printf("Chưa kết nối. Hãy kết nối trước.\n"); return; }
    const char **ks = NULL;
    int kit;
    for (kit = 0; keys[kit][0] && !ks; kit++)
        if (strcmp(keys[kit][0], d->type) == 0)
            ks = keys[kit];
    if (ks == NULL) {
        printf("Loại %s không có thông số cài đặt (chỉ đọc).\n", d->type);
        return;
    }
    printf("Các thông số cài đặt được: ");
    int j;
    for (j = 1; ks[j]; j++)
        printf("%s ", ks[j]);
    printf("\nNhập k=v (cách nhau bởi dấu cách), ví dụ: %s=. Xem mặc định qua INFO.\n",
           ks[1]);
    char input[480];
    if (read_line(input, sizeof input) < 0)
        return;
    if (input[0] == '\0') {
        printf("Hủy.\n");
        return;
    }
    char req[600], resp[480];
    cmd_join(req, sizeof req, d->dev_id, t->token, "SET ");
    size_t n = strlen(req);
    snprintf(req + n, sizeof req - n, "%s", input);
    int code = tcp_request(d->ip, d->port, req, resp, sizeof resp);
    printf("%s\n", code == 140 ? "Đã cập nhật thông số." : err_vi(code));
}

/** ACT: điều khiển trực tiếp - START/STOP cho FAN/HEATER/MIST, NOW cho FEEDER/DRINKER. */
static void dev_act(struct cdev *d)
{
    struct tkn *t = tkn_for(d->dev_id);
    if (!t) { printf("Chưa kết nối. Hãy kết nối trước.\n"); return; }
    char action[64];
    if (strcmp(d->type, "FEEDER") == 0 || strcmp(d->type, "DRINKER") == 0) {
        printf("Nhập 'NOW' hoặc 'NOW <số lượng>' (mặc định %s): ",
               strcmp(d->type, "FEEDER") == 0 ? "w" : "vw");
        if (read_line(action, sizeof action) < 0)
            return;
    } else {
        printf("Bắt đầu hay dừng (START/STOP)? ");
        if (read_line(action, sizeof action) < 0)
            return;
    }
    char req[512], resp[480];
    cmd_join(req, sizeof req, d->dev_id, t->token, "ACT ");
    size_t n = strlen(req);
    snprintf(req + n, sizeof req - n, "%s", action);
    int code = tcp_request(d->ip, d->port, req, resp, sizeof resp);
    printf("%s\n", code == 160 ? "Đã thực hiện." : err_vi(code));
}

/** MODE AUTO: đưa FAN/HEATER/MIST trở lại chế độ tự động. */
static void dev_auto(struct cdev *d)
{
    struct tkn *t = tkn_for(d->dev_id);
    if (!t) { printf("Chưa kết nối. Hãy kết nối trước.\n"); return; }
    if (strcmp(d->type, "FAN") && strcmp(d->type, "HEATER") &&
        strcmp(d->type, "MIST")) {
        printf("Thiết bị này không có chế độ tự động.\n");
        return;
    }
    char req[512], resp[480];
    cmd_join(req, sizeof req, d->dev_id, t->token, "MODE AUTO");
    int code = tcp_request(d->ip, d->port, req, resp, sizeof resp);
    printf("%s\n", code == 150 ? "Đã chuyển sang chế độ tự động." : err_vi(code));
}

/** Menu "Điều khiển thiết bị": chọn một thiết bị rồi thao tác (các mục hiện theo loại thiết bị). */
static void menu_device(struct store *s)
{
    struct cdev *d;
    if (!pick_dev(s, &d))
        return;
    for (;;) {
        printf("\n-- Thiết bị %s [%s] --\n", d->dev_id, d->type);
        printf("  1. Kết nối (lấy token)\n");
        printf("  2. Đổi mật khẩu\n");
        printf("  3. Thông tin\n");
        printf("  4. Bật/tắt nguồn\n");
        int has_params = strcmp(d->type, "SENSOR") != 0 &&
                         strcmp(d->type, "EGG") != 0;
        if (has_params)
            printf("  5. Đặt thông số\n");
        printf("  6. Điều khiển trực tiếp\n");
        if (strcmp(d->type, "FAN") == 0 || strcmp(d->type, "HEATER") == 0 ||
            strcmp(d->type, "MIST") == 0)
            printf("  7. Chế độ tự động (AUTO)\n");
        printf("  0. Quay lại\n");
        char buf[8];
        if (read_line(buf, sizeof buf) < 0)
            return;
        switch (buf[0]) {
        case '1': dev_connect(d, s); break;
        case '2': dev_change_pass(d); break;
        case '3': dev_info(d); break;
        case '4': dev_power(d); break;
        case '5': if (has_params) dev_set_params(d); break;
        case '6': dev_act(d); break;
        case '7': dev_auto(d); break;
        case '0': return;
        }
    }
}

/** Một dòng của màn tổng quan: kết quả INFO của một thiết bị đã được tóm tắt. */
struct ov_row {
    char text[160];
};

/**
 * Dùng MỘT mật khẩu để CONNECT mọi thiết bị trong `idx` chưa có token.
 * Thiết bị nào mật khẩu khác thì bị bỏ qua (vẫn hiện "chưa kết nối").
 * @return số thiết bị kết nối thành công thêm
 */
static int overview_connect_all(struct store *s, const int *idx, int n,
                                const char *pass)
{
    int i, ok = 0;
    for (i = 0; i < n; i++) {
        struct cdev *d = &s->devs[idx[i]];
        char req[512], resp[480], tok[TOKEN_HEX + 1];
        if (tkn_for(d->dev_id))
            continue;
        snprintf(req, sizeof req, "CONNECT %s %s %s", d->dev_id, s->appid, pass);
        if (tcp_request(d->ip, d->port, req, resp, sizeof resp) == 100 &&
            sscanf(resp, "%32s", tok) == 1) {
            tkn_set(d->dev_id, d->ip, d->port, tok);
            ok++;
        }
    }
    return ok;
}

/**
 * @brief Màn "Tổng quan chuồng": hỏi INFO của MỌI thiết bị trong chuồng rồi
 *        gom lại một bảng (nhiệt độ/độ ẩm trung bình của các SENSOR, tổng
 *        trứng, số thiết bị đang chạy) cùng một dòng cho mỗi thiết bị.
 *
 * Thiết bị chưa có token thì hỏi một mật khẩu chung để kết nối cả loạt.
 */
static void show_overview(struct store *s, const struct coop *c)
{
    static struct ov_row rows[CDEV_MAX];
    int idx[CDEV_MAX], n = 0, i;
    for (i = 0; i < s->ndevs; i++)
        if (s->devs[i].coop_id == c->id)
            idx[n++] = i;
    if (n == 0) {
        printf("Chuồng này chưa có thiết bị. Hãy quét và thêm thiết bị (mục 2).\n");
        return;
    }

    int missing = 0;
    for (i = 0; i < n; i++)
        if (!tkn_for(s->devs[idx[i]].dev_id))
            missing++;
    if (missing > 0) {
        printf("Có %d thiết bị chưa kết nối. Nhập mật khẩu để kết nối tất cả "
               "(Enter = bỏ qua): ", missing);
        char pass[PASS_MAX + 1];
        if (read_line(pass, sizeof pass) > 0)
            overview_connect_all(s, idx, n, pass);
    }

    double tsum = 0, hsum = 0;
    long eggs = 0;
    int nsens = 0, negg = 0, running = 0, offline = 0;
    for (i = 0; i < n; i++) {
        struct cdev *d = &s->devs[idx[i]];
        struct tkn *t = tkn_for(d->dev_id);
        char *out = rows[i].text;
        size_t osz = sizeof rows[i].text;
        if (!t) {
            snprintf(out, osz, "chưa kết nối");
            offline++;
            continue;
        }
        char req[512], resp[480], v[64], pw[16];
        cmd_join(req, sizeof req, d->dev_id, t->token, "INFO");
        int code = tcp_request(d->ip, d->port, req, resp, sizeof resp);
        if (code != 120) {
            snprintf(out, osz, "%s", err_vi(code));
            offline++;
            continue;
        }
        info_get(resp, "power", pw, sizeof pw);
        if (strcmp(pw, "OFF") == 0) {
            snprintf(out, osz, "TẮT nguồn");
            continue;
        }
        if (strcmp(d->type, "SENSOR") == 0) {
            char hv[32];
            info_get(resp, "temp", v, sizeof v);
            info_get(resp, "hum", hv, sizeof hv);
            snprintf(out, osz, "nhiệt độ %s °C, độ ẩm %s %%", v, hv);
            tsum += atof(v);
            hsum += atof(hv);
            nsens++;
        } else if (strcmp(d->type, "EGG") == 0) {
            info_get(resp, "eggs", v, sizeof v);
            snprintf(out, osz, "%s trứng", v);
            eggs += atol(v);
            negg++;
        } else if (strcmp(d->type, "FEEDER") == 0 ||
                   strcmp(d->type, "DRINKER") == 0) {
            info_get(resp, "total", v, sizeof v);
            snprintf(out, osz, "đã cấp tổng %s", v);
        } else {                         /* FAN / HEATER / MIST */
            char md[16], rn[8];
            info_get(resp, "mode", md, sizeof md);
            info_get(resp, "running", rn, sizeof rn);
            int on = strcmp(rn, "1") == 0;
            snprintf(out, osz, "%s (%s)", on ? "ĐANG CHẠY" : "dừng",
                     strcmp(md, "AUTO") == 0 ? "tự động" : "thủ công");
            if (on)
                running++;
        }
    }

    printf("\n== Tổng quan chuồng #%d: %s ==\n", c->id, c->name);
    printf("  Gà: %d", c->count);
    if (nsens)
        printf("   Nhiệt độ: %.1f °C   Độ ẩm: %.1f %%", tsum / nsens, hsum / nsens);
    else
        printf("   Nhiệt độ: --   Độ ẩm: --");
    if (negg)
        printf("   Trứng: %ld", eggs);
    else
        printf("   Trứng: --");
    printf("\n  Thiết bị: %d (đang chạy %d, chưa đọc được %d)\n", n, running,
           offline);
    for (i = 0; i < n; i++) {
        struct cdev *d = &s->devs[idx[i]];
        printf("    %-8s %-8s %s\n", d->dev_id, d->type, rows[i].text);
    }
}

/** Menu "Tổng quan chuồng": chọn một chuồng rồi xem toàn bộ trạng thái trong một màn. */
static void menu_overview(struct store *s)
{
    if (s->ncoops == 0) {
        printf("Chưa có chuồng nào. Hãy thêm chuồng ở mục 1.\n");
        return;
    }
    printf("\n-- Chọn chuồng --\n");
    int i, j;
    for (i = 0; i < s->ncoops; i++) {
        int nd = 0;
        for (j = 0; j < s->ndevs; j++)
            if (s->devs[j].coop_id == s->coops[i].id)
                nd++;
        printf("  #%d %s (tb=%d)\n", s->coops[i].id, s->coops[i].name, nd);
    }
    printf("Số chuồng (0 = quay lại): ");
    char buf[64];
    if (read_line(buf, sizeof buf) < 0)
        return;
    int sel = atoi(buf);
    if (sel <= 0)
        return;
    struct coop *c = store_find_coop(s, sel);
    if (!c) {
        printf("Không có chuồng đó.\n");
        return;
    }
    show_overview(s, c);
}

/** Điểm vào: nạp dữ liệu (tạo App ID nếu chưa có) rồi chạy menu chính. */
int main(int argc, char **argv)
{
    if (argc > 1)
        g_dir = argv[1];
    if (argc > 2)
        strncpy(g_bcast, argv[2], IP_MAX);

    struct store s;
    if (store_load(g_dir, &s) != 0) {
        fprintf(stderr, "Không khởi tạo được dữ liệu trong %s\n", g_dir);
        return 1;
    }
    for (;;) {
        printf("\n===== ĐIỀU KHIỂN CHUỒNG GÀ IoT =====\n");
        printf("App ID: %s  Dữ liệu: %s  Quét: %s\n", s.appid, g_dir, g_bcast);
        printf("  1. Quản lý chuồng\n");
        printf("  2. Quét thiết bị mạng\n");
        printf("  3. Điều khiển thiết bị\n");
        printf("  4. Tổng quan chuồng\n");
        printf("  0. Thoát\n");
        char buf[8];
        if (read_line(buf, sizeof buf) < 0)
            break;
        switch (buf[0]) {
        case '1': menu_coops(&s); break;
        case '2': menu_scan(&s); break;
        case '3': menu_device(&s); break;
        case '4': menu_overview(&s); break;
        case '0': return 0;
        }
    }
    return 0;
}
