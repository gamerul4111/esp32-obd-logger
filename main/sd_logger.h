#pragma once

#include <stdio.h>

#ifdef __cplusplus
extern "C" {
#endif

void  sd_logger_init(void);
void  sd_logger_task(void *arg);
FILE *sd_logger_get_file(void);
void  sd_logger_get_info(bool *mounted, uint64_t *total_mb, uint64_t *free_mb);
void  sd_logger_rotate_file(void);  // Create predict_[TIMESTAMP].csv on WiFi connection
void  sd_logger_signal_wifi_connected(void);  // Signal from WiFi handler

#ifdef __cplusplus
}
#endif
