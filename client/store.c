/** @file client/store.c  Đọc/ghi data/app_id và data/farm.db; mô tả hàm xem client/store.h. */
#include "client/store.h"

#include "common/net.h"
#include "common/proto.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

/**
 * Đọc App ID (8 hex) từ `dir/app_id`; nếu chưa có hoặc hỏng thì tạo mới ngẫu
 * nhiên và ghi lại. Kết quả vào `out` (>= 9 byte). Luôn trả 0.
 */
static int ensure_appid(const char *dir, char *out)
{
    char path[512];
    snprintf(path, sizeof path, "%s/app_id", dir);
    FILE *f = fopen(path, "r");
    if (f) {
        char buf[32];
        if (fgets(buf, sizeof buf, f)) {
            size_t n = strlen(buf);
            if (n && buf[n - 1] == '\n')
                buf[--n] = '\0';
            if (strlen(buf) == APP_ID_HEX) {
                strncpy(out, buf, APP_ID_HEX);
                out[APP_ID_HEX] = '\0';
                fclose(f);
                return 0;
            }
        }
        fclose(f);
    }
    /* create */
    char hex[APP_ID_HEX * 2 + 1];
    random_hex(hex, APP_ID_HEX);
    strncpy(out, hex, APP_ID_HEX);
    out[APP_ID_HEX] = '\0';
    mkdir(dir, 0755);
    f = fopen(path, "w");
    if (f) {
        fprintf(f, "%s\n", out);
        fclose(f);
    }
    return 0;
}

int store_load(const char *dir, struct store *s)
{
    memset(s, 0, sizeof *s);
    if (ensure_appid(dir, s->appid) != 0)
        return -1;
    char path[512];
    snprintf(path, sizeof path, "%s/farm.db", dir);
    FILE *f = fopen(path, "r");
    if (f == NULL)
        return 0;
    char line[600];
    while (fgets(line, sizeof line, f)) {
        char *nl = strchr(line, '\n');
        if (nl)
            *nl = '\0';
        if (line[0] == 'C' && s->ncoops < COOP_MAX) {
            /* C|coop_id|name|count|note */
            struct coop c;
            if (sscanf(line, "C|%d|%63[^|]|%d|%159[^|]",
                       &c.id, c.name, &c.count, c.note) == 4)
                s->coops[s->ncoops++] = c;
        } else if (line[0] == 'D' && s->ndevs < CDEV_MAX) {
            struct cdev d;
            int portv;
            if (sscanf(line, "D|%d|%8s|%15[^|]|%63[^|]|%d",
                       &d.coop_id, d.dev_id, d.type, d.ip, &portv) == 5) {
                d.port = portv;
                s->devs[s->ndevs++] = d;
            }
        }
    }
    fclose(f);
    return 0;
}

int store_save(const char *dir, const struct store *s)
{
    char path[512], tmp[600];
    snprintf(path, sizeof path, "%s/farm.db", dir);
    snprintf(tmp, sizeof tmp, "%s/farm.db.tmp", dir);
    mkdir(dir, 0755);
    FILE *f = fopen(tmp, "w");
    if (f == NULL)
        return -1;
    int i;
    for (i = 0; i < s->ncoops; i++) {
        const struct coop *c = &s->coops[i];
        fprintf(f, "C|%d|%s|%d|%s\n", c->id, c->name, c->count, c->note);
    }
    for (i = 0; i < s->ndevs; i++) {
        const struct cdev *d = &s->devs[i];
        fprintf(f, "D|%d|%s|%s|%s|%d\n", d->coop_id, d->dev_id, d->type,
                d->ip, d->port);
    }
    fclose(f);
    return rename(tmp, path);
}

struct coop *store_find_coop(struct store *s, int id)
{
    int i;
    for (i = 0; i < s->ncoops; i++)
        if (s->coops[i].id == id)
            return &s->coops[i];
    return NULL;
}

struct cdev *store_find_dev(struct store *s, const char *dev_id)
{
    int i;
    for (i = 0; i < s->ndevs; i++)
        if (strcmp(s->devs[i].dev_id, dev_id) == 0)
            return &s->devs[i];
    return NULL;
}
