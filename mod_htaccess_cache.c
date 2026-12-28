#include "httpd.h"
#include "http_config.h"
#include "http_log.h"
#include "apr_strings.h"

module AP_MODULE_DECLARE_DATA htaccess_cache_module;

typedef struct cache_entry cache_entry;

struct cache_entry {
    const char *dir;
    int override;
    ap_conf_vector_t *htaccess;
    const char *fpath;
    apr_time_t mtime;
    cache_entry *next;
};

static apr_status_t get_htaccess_config(request_rec *r, cmd_parms *parms, const char *access_name, ap_conf_vector_t **conf, const char **full_name, const char **errmsg);
static cache_entry *find_entry(const char *dir, int override);
static apr_status_t load_and_cache(request_rec *r, cmd_parms parms, const char *access_name, ap_conf_vector_t **conf, const char **full_name, const char **errmsg);
static const char *parse_file(cmd_parms *parms, ap_conf_vector_t *conf);
static void add_entry(const cmd_parms *parms, ap_conf_vector_t *conf, apr_time_t mtime);
static int mtime_changed(const cache_entry *entry, apr_pool_t *p);
static apr_status_t get_mtime(const char *fpath, apr_pool_t *p, apr_time_t *mtime);
static void invalidate_cache(request_rec *r);
static apr_status_t clear_cache(void *unused);
static void child_init(apr_pool_t *p, server_rec *s);
static void register_hooks(apr_pool_t *p);

static apr_pool_t *cache_pool = NULL;
static cache_entry *cache = NULL;
static int cache_valid = 1;

static apr_status_t get_htaccess_config(request_rec *r, cmd_parms *parms, const char *access_name, ap_conf_vector_t **conf, const char **full_name, const char **errmsg) {
    cache_entry *entry;

    if (!cache_valid) {
        return AP_DECLINED;
    }

    entry = find_entry(parms->path, parms->override);
    if (!entry) {
        return load_and_cache(r, *parms, access_name, conf, full_name, errmsg);
    }
    if (mtime_changed(entry, r->pool)) {
        invalidate_cache(r);
        return AP_DECLINED;
    }

    *conf = entry->htaccess;
    *full_name = entry->fpath;
    return APR_SUCCESS;
}

static cache_entry *find_entry(const char *dir, int override) {
    cache_entry *entry;

    for (entry = cache; entry != NULL; entry = entry->next) {
        if (entry->override == override && strcmp(entry->dir, dir) == 0) {
            return entry;
        }
    }
    return NULL;
}

static apr_status_t load_and_cache(request_rec *r, cmd_parms parms, const char *access_name, ap_conf_vector_t **conf, const char **full_name, const char **errmsg) {
    ap_configfile_t *f;
    apr_time_t mtime;
    apr_status_t status;

    *full_name = ap_make_full_path(r->pool, parms.path, access_name);
    status = get_mtime(*full_name, r->pool, &mtime);
    if (status != APR_SUCCESS) {
        return status;
    }
    status = ap_run_open_htaccess(r, parms.path, access_name, &f, full_name);
    if (status != APR_SUCCESS) {
        return status;
    }

    f->name = apr_pstrdup(cache_pool, f->name);
    parms.config_file = f;
    parms.pool = cache_pool;
    parms.temp_pool = cache_pool;
    parms.path = apr_pstrdup(cache_pool, parms.path);

    *conf = ap_create_per_dir_config(cache_pool);
    *errmsg = parse_file(&parms, *conf);
    ap_cfg_closefile(f);
    if (*errmsg) {
        return APR_EGENERAL;
    }

    add_entry(&parms, *conf, mtime);
    ap_log_rerror(APLOG_MARK, APLOG_TRACE1, 0, r, "cached %s", *full_name);
    return APR_SUCCESS;
}

static const char *parse_file(cmd_parms *parms, ap_conf_vector_t *conf) {
    ap_directive_t *temptree = NULL;
    const char *errmsg;

    errmsg = ap_build_config(parms, cache_pool, cache_pool, &temptree);
    return errmsg ? errmsg : ap_walk_config(temptree, parms, conf);
}

static void add_entry(const cmd_parms *parms, ap_conf_vector_t *conf, apr_time_t mtime) {
    cache_entry *entry = apr_palloc(cache_pool, sizeof(*entry));

    entry->dir = parms->path;
    entry->override = parms->override;
    entry->htaccess = conf;
    entry->fpath = parms->config_file->name;
    entry->mtime = mtime;
    entry->next = cache;
    cache = entry;
}

static int mtime_changed(const cache_entry *entry, apr_pool_t *p) {
    apr_time_t mtime;

    return get_mtime(entry->fpath, p, &mtime) != APR_SUCCESS || mtime != entry->mtime;
}

static apr_status_t get_mtime(const char *fpath, apr_pool_t *p, apr_time_t *mtime) {
    apr_file_t *file;
    apr_finfo_t finfo;
    apr_status_t status;

    status = apr_file_open(&file, fpath, APR_READ, APR_OS_DEFAULT, p);
    if (status != APR_SUCCESS) {
        return status;
    }

    status = apr_file_info_get(&finfo, APR_FINFO_MTIME, file);
    apr_file_close(file);
    *mtime = finfo.mtime;
    return status;
}

static void invalidate_cache(request_rec *r) {
    while (r->main) {
        r = r->main;
    }
    cache_valid = 0;
    apr_pool_cleanup_register(r->pool, NULL, clear_cache, apr_pool_cleanup_null);
}

static apr_status_t clear_cache(void *unused) {
    apr_pool_clear(cache_pool);
    cache = NULL;
    cache_valid = 1;
    return APR_SUCCESS;
}

static void child_init(apr_pool_t *p, server_rec *s) {
    apr_pool_create(&cache_pool, s->process->pool);
}

static void register_hooks(apr_pool_t *p) {
    ap_hook_child_init(child_init, NULL, NULL, APR_HOOK_MIDDLE);
    ap_hook_get_htaccess_config(get_htaccess_config, NULL, NULL, APR_HOOK_MIDDLE);
}

AP_DECLARE_MODULE(htaccess_cache) = {
    STANDARD20_MODULE_STUFF,
    NULL,
    NULL,
    NULL,
    NULL,
    NULL,
    register_hooks
};
