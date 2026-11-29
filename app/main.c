#include "storage.h"
#include "ui.h"

#include <signal.h>
#include <stdio.h>

int main(void)
{
    const char *path = "app.dat";
    Model model;
    int status;

    /* B10: thiết bị rút điện giữa chừng -> send() trả EPIPE thay vì
     * giết app bằng SIGPIPE (send_all đã dùng MSG_NOSIGNAL). */
    signal(SIGPIPE, SIG_IGN);

    model_init(&model);
    if (storage_load(path, &model) < 0) {
        fprintf(stderr, "Loi: khong the doc %s.\n", path);
        model_free(&model);
        return 1;
    }
    status = ui_menu(&model, stdin, stdout);
    if (status == 0 && storage_save(path, &model) < 0) {
        fprintf(stderr, "Loi: khong the luu %s.\n", path);
        status = -1;
    }
    model_free(&model);
    return status < 0 ? 1 : 0;
}
