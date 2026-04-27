#pragma once

#ifdef __cplusplus
extern "C" {
#endif

// Faza 1: initializeaza stack-ul si porneste WiFi (non-blocking, nu asteapta conexiunea)
void        wifi_manager_start(void);

// Faza 2: asteapta conexiunea (cu timeout). Apeleaza DUPA sd_logger_init().
void        wifi_manager_wait_connected(void);

// Pastreaza si varianta completa pentru compatibilitate
void        wifi_manager_init(void);

const char *wifi_manager_get_ip(void);

#ifdef __cplusplus
}
#endif
