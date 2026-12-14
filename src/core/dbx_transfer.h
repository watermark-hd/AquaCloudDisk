/*
 * dbx_transfer.h - ファイルのダウンロード／アップロード（内容検証つき）
 *
 * 仕様書 5章：一時ファイルに書き込み → content_hash 確認 → 正式名称へ。
 * 既存ファイルは、利用者が入れ替えを選んだとき（DBX_CONFLICT_REPLACE）以外は上書きしない。
 *ファイル全体を RAM に載せない。
 */
#ifndef DBX_TRANSFER_H
#define DBX_TRANSFER_H

#include "dbx_files.h"

/* 単一ファイルの上限。実機で試験した大きさまでとする（0.1 は 100 MiB、0.2 で 2 GiB） */
#define DBX_MAX_FILE_SIZE (2.0 * 1024 * 1024 * 1024)

/* これより大きいファイルは分割して送る（1 回の要求は API の制限で 150 MiB まで） */
#define DBX_SINGLE_UPLOAD (16.0 * 1024 * 1024)
/* 分割の大きさ。API の制限で 4 MiB の倍数 */
#define DBX_UPLOAD_PART   (16.0 * 1024 * 1024)

/* 一時ファイル名の先頭（保存先と同じフォルダに作る。元の名前が長くても作れるよう固定長） */
#define DBX_PART_PREFIX ".aqcpart-"

/* 同名の項目があるときの動作 */
enum {
    DBX_CONFLICT_STOP    = 0,  /* 何もせず DBX_ERR_EXISTS を返す */
    DBX_CONFLICT_RENAME  = 1,  /* 別名を付けて両方残す */
    DBX_CONFLICT_REPLACE = 2   /* 入れ替える。対象はファイルだけで、失敗したら元のファイルが残る */
};

/* ダウンロード。
 *  local_dest: 既存フォルダならその中に元の名前で、そうでなければそのファイル名で保存
 *  conflict: DBX_CONFLICT_*。別名は "名前 (1).拡張子" の形
 *  final_path: 実際に保存したパス（DBX_PATH_MAX 以上） */
dbx_status dbx_download_file(dbx_ctx *c, const char *remote, const char *local_dest,
                             int conflict,
                             dbx_progress_cb progress, void *user,
                             char *final_path, dbx_meta *meta, dbx_resp *err);

/* アップロード。
 *  remote: "/" で終わるか空ならその中に元の名前で送る。NFC に正規化する
 *  conflict: DBX_CONFLICT_*。別名は Dropbox 側で決まる
 *  meta: 保存された結果（path_display など） */
dbx_status dbx_upload_file(dbx_ctx *c, const char *local, const char *remote,
                           int conflict,
                           dbx_progress_cb progress, void *user,
                           dbx_meta *meta, dbx_resp *err);

#endif
