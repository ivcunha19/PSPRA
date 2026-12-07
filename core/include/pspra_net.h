#ifndef PSPRA_NET_H
#define PSPRA_NET_H

#include "rc_client.h"

int pspra_net_init(void);
void pspra_net_shutdown(void);
void pspra_net_process_completed(void);

/* Offline Cache & Softcore Sync API */
void pspra_net_set_offline_mode(int offline);
int pspra_net_is_offline_mode(void);
int pspra_net_has_offline_cache(const char* rom_md5);
int pspra_net_get_pending_unlock_count(void);
int pspra_net_sync_pending_unlocks(int* out_synced, int* out_failed);

void pspra_server_call(const rc_api_request_t* request,
                       rc_client_server_callback_t callback,
                       void* callback_data,
                       rc_client_t* client);

#define pspRaServerCall pspra_server_call

#endif
