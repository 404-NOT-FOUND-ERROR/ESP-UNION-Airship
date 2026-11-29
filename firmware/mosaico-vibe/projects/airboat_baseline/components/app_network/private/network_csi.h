// SPDX-License-Identifier: Apache-2.0
#pragma once
#include "app_network_csi.h"
#include "sdkconfig.h"

#if CONFIG_ESP_WIFI_CSI_ENABLED
void network_csi_init(struct app_network *s);
void network_csi_radio_started(struct app_network *s);
void network_csi_tick(struct app_network *s);
void network_csi_interrupt(struct app_network *s, const char *reason);
void network_csi_dispose(struct app_network *s);
#else
#define network_csi_init(s) ((void)(s))
#define network_csi_radio_started(s) ((void)(s))
#define network_csi_tick(s) ((void)(s))
#define network_csi_interrupt(s, reason) ((void)(s))
#define network_csi_dispose(s) ((void)(s))
#endif
