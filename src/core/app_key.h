/*
 * app_key.h - Dropbox の App key（OAuth の client_id）
 *
 * PKCE の公開クライアントでは App key は秘密情報ではなく、配布物に含めてよい。
 * App secret は絶対にここへ書かないこと（AquaCloudDisk では使わない）。
 */
#ifndef APP_KEY_H
#define APP_KEY_H

#define DBX_APP_KEY "r3r3fw4ae0wu0ox"

#endif
