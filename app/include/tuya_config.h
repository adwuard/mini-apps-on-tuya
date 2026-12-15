/**
 * @file tuya_config.h
 * @brief IoT product + license configuration for cloud voice and MCP.
 *
 * Real credentials live in a GITIGNORED tuya_config_secrets.h (copy the
 * .example next to it and fill it in). Nothing secret is committed.
 */

#ifndef TUYA_CONFIG_H_
#define TUYA_CONFIG_H_

#include "tuya_cloud_types.h"

#ifndef TUYA_PRODUCT_ID
#define TUYA_PRODUCT_ID ""
#endif

#if __has_include("tuya_config_secrets.h")
#include "tuya_config_secrets.h"
#endif

/* OpenSDK demo credentials: empty unless a secrets header or the build sets
 * them. Device license flashed on the board (tuya_authorize_read) wins. */
#ifndef TUYA_OPENSDK_UUID
#define TUYA_OPENSDK_UUID ""
#endif
#ifndef TUYA_OPENSDK_AUTHKEY
#define TUYA_OPENSDK_AUTHKEY ""
#endif

#endif /* TUYA_CONFIG_H_ */
