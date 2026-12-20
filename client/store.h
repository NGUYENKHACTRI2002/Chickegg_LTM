#ifndef CLIENT_STORE_H
#define CLIENT_STORE_H

#include <stddef.h>

#define COOP_NAME_MAX  63
#define COOP_NOTE_MAX  159
#define COOP_MAX       64
#define CDEV_MAX       256
#define IP_MAX         63

/**
 * @file client/store.h
 * @brief Dữ liệu controller lưu trên đĩa (thư mục data/): App ID, danh sách
 *        chuồng gà (coop) và các thiết bị đã được gán vào chuồng.
 *
 * File data/farm.db, mỗi dòng một bản ghi:
 *   C|<id chuồng>|<tên>|<số gà>|<ghi chú>
 *   D|<id chuồng>|<id thiết bị>|<loại>|<ip>|<cổng>
 */

/** Một chuồng gà. Ví dụ: id=1, name="Chuồng A", count=120, note="Giữ ấm 28°C". */
struct coop {
    int  id;                        /**< số thứ tự chuồng (không đổi, kể cả khi xóa chuồng khác) */
    char name[COOP_NAME_MAX + 1];   /**< tên chuồng */
    int  count;                     /**< số gà */
    char note[COOP_NOTE_MAX + 1];   /**< ghi chú tự do (không chứa '|') */
};

/** Một thiết bị đã thêm vào chuồng, kèm địa chỉ để kết nối lại (ip:port). */
struct cdev {
    int  coop_id;          /**< chuồng sở hữu thiết bị (0 = chưa gán) */
    char dev_id[9];        /**< id thiết bị, 8 hex */
    char type[16];         /**< SENSOR/EGG/FEEDER/DRINKER/FAN/HEATER/MIST */
    char ip[IP_MAX + 1];   /**< IP tìm thấy khi quét */
    int  port;             /**< cổng TCP để điều khiển */
};

/** Toàn bộ dữ liệu đang giữ trong RAM của controller. */
struct store {
    char appid[9];                /**< App ID (8 hex) của controller này */
    struct coop coops[COOP_MAX];  /**< tối đa 64 chuồng */
    int ncoops;                   /**< số chuồng hiện có */
    struct cdev devs[CDEV_MAX];   /**< tối đa 256 thiết bị */
    int ndevs;                    /**< số thiết bị hiện có */
};

/**
 * @brief Nạp dữ liệu từ thư mục `dir`. Chưa có `app_id` thì tự tạo (8 hex ngẫu
 *        nhiên) và lưu lại; chưa có `farm.db` thì trả store rỗng.
 *        Dòng hỏng trong farm.db bị bỏ qua.
 * @return 0 nếu OK, -1 nếu lỗi
 */
int  store_load(const char *dir, struct store *s);

/**
 * @brief Lưu store xuống `dir/farm.db`, an toàn khi mất điện (ghi file tạm
 *        rồi rename). @return 0 nếu OK, -1 nếu lỗi
 */
int  store_save(const char *dir, const struct store *s);

/** Tìm chuồng theo id. @return con trỏ tới chuồng, hoặc NULL nếu không có. */
struct coop *store_find_coop(struct store *s, int id);

/** Tìm thiết bị theo id 8 hex. @return con trỏ tới thiết bị, hoặc NULL. */
struct cdev *store_find_dev(struct store *s, const char *dev_id);

#endif
