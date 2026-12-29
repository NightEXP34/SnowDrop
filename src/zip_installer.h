#ifndef ZIP_INSTALLER_H
#define ZIP_INSTALLER_H

#include <stdint.h>

typedef struct {
    int ok;
    char app_name[64];
    char folder_name[64];
    char executable[64];
    char install_path[512];
    int registered_experimental;
    char message[192];
    int was_existing;     /* 1 if <sd_root>/apps/<folder>/app.json existed before extraction */
    int is_safety_error;  /* 1 if rejected for security (Zip-Slip, unsafe path, symlink, Zip-Bomb) */
} zip_install_result_t;

typedef struct {
    int exists;
    char folder[64];
    char name[64];
    char executable[64];
    char repo[96];
    char tag[32];
    char source[24]; /* "verified", "github", "local", "self" */
} zip_app_meta_t;

/* Removes <sd_root>/.snowdrop-tmp recursively. Returns the number of
 * entries removed (0 if nothing was there). */
uint32_t zip_cleanup_tmp(const char *sd_root);

/* Installs a Snowsky Disc v2.73 applet from a ZIP archive.
 * registry_path NULL means "/usr/data/fiio/third_party_apps.json".
 * Returns 0 on success, non-zero on any failure (res->message explains). */
int zip_install_applet(const char *sd_root,
                       const char *zip_path,
                       int experimental_register,
                       const char *registry_path,
                       zip_install_result_t *res);

/* Writes <app_dir>/.snowdrop-meta.json atomically (tmp + rename). */
int zip_write_meta(const char *app_dir, const char *repo, const char *tag, const char *source);

/* Reads app.json and .snowdrop-meta.json from <app_dir> into out. */
int zip_read_meta(const char *app_dir, zip_app_meta_t *out);

/* diskOS Hybrid Bridge: managed app.conf support. */
#define DISKOS_MANAGED_MARKER "# managed-by: snowdrop"
#define DISKOS_MAX_APPS 24

/* Writes <apps_dir>/<folder>/app.conf atomically. Never clobbers an
 * existing unmanaged app.conf. Returns 0 on success or when left untouched. */
int diskos_sync_app_conf(const char *folder, const char *display_name, const char *exec_abs_path);

/* Removes <apps_dir>/<folder>/app.conf only when it is snowdrop-managed. */
int diskos_remove_app_conf(const char *folder);

/* Syncs app.conf for existing SD apps missing one. Returns count synced. */
int diskos_sync_existing_apps(const char *sd_root);

#endif /* ZIP_INSTALLER_H */