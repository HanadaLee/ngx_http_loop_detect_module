
/*
 * Copyright (C) Hanada
 */


#include <ngx_config.h>
#include <ngx_core.h>
#include <ngx_http.h>


#define NGX_HTTP_LOOP_DETECT_VARIABLE_CURRENT_LOOPS          0
#define NGX_HTTP_LOOP_DETECT_VARIABLE_PROXY_ADD_CDN_LOOP     1


typedef struct {
    ngx_flag_t       enable;
    ngx_str_t        cdn_id;
    ngx_uint_t       status_code;
    ngx_int_t        max_allow_loops;

    ngx_int_t        http_cdn_loop_index;
} ngx_http_loop_detect_conf_t;


typedef struct {
    ngx_str_t        before;
    ngx_str_t        after;
    ngx_int_t        current_loops;
} ngx_http_loop_detect_ctx_t;


static ngx_int_t ngx_http_loop_detect_parse_cdn_info(u_char *start, size_t len,
    ngx_str_t cdn_id, ngx_int_t *current_loops);
static ngx_int_t ngx_http_loop_detect_parse_cdn_loop(ngx_http_request_t *r,
    ngx_http_loop_detect_ctx_t *ctx);
static ngx_int_t ngx_http_loop_detect_handler(ngx_http_request_t *r);
static void *ngx_http_loop_detect_create_conf(ngx_conf_t *cf);
static char *ngx_http_loop_detect_merge_conf(ngx_conf_t *cf, void *parent,
    void *child);
static ngx_int_t ngx_http_loop_detect_add_variables(ngx_conf_t *cf);
static ngx_int_t ngx_http_loop_detect_variable(ngx_http_request_t *r,
    ngx_http_variable_value_t *v, uintptr_t data);
static ngx_int_t ngx_http_loop_detect_init(ngx_conf_t *cf);


static ngx_conf_num_bounds_t  ngx_http_loop_detect_status_bounds = {
    ngx_conf_check_num_bounds, 400, 599
};


static ngx_str_t  ngx_http_cdn_loop_headers = ngx_string("http_cdn_loop");


static ngx_command_t  ngx_http_loop_detect_commands[] = {

    { ngx_string("loop_detect"),
      NGX_HTTP_MAIN_CONF|NGX_HTTP_SRV_CONF|NGX_HTTP_LOC_CONF|NGX_CONF_FLAG,
      ngx_conf_set_flag_slot,
      NGX_HTTP_LOC_CONF_OFFSET,
      offsetof(ngx_http_loop_detect_conf_t, enable),
      NULL },

    { ngx_string("loop_detect_cdn_id"),
      NGX_HTTP_MAIN_CONF|NGX_HTTP_SRV_CONF|NGX_HTTP_LOC_CONF|NGX_CONF_TAKE1,
      ngx_conf_set_str_slot,
      NGX_HTTP_LOC_CONF_OFFSET,
      offsetof(ngx_http_loop_detect_conf_t, cdn_id),
      NULL },

    { ngx_string("loop_detect_status"),
      NGX_HTTP_MAIN_CONF|NGX_HTTP_SRV_CONF|NGX_HTTP_LOC_CONF|NGX_CONF_TAKE1,
      ngx_conf_set_num_slot,
      NGX_HTTP_LOC_CONF_OFFSET,
      offsetof(ngx_http_loop_detect_conf_t, status_code),
      &ngx_http_loop_detect_status_bounds },

    { ngx_string("loop_detect_max_allow_loops"),
      NGX_HTTP_MAIN_CONF|NGX_HTTP_SRV_CONF|NGX_HTTP_LOC_CONF|NGX_CONF_TAKE1,
      ngx_conf_set_num_slot,
      NGX_HTTP_LOC_CONF_OFFSET,
      offsetof(ngx_http_loop_detect_conf_t, max_allow_loops),
      NULL },

      ngx_null_command
};


static ngx_http_module_t  ngx_http_loop_detect_module_ctx = {
    ngx_http_loop_detect_add_variables,  /* preconfiguration */
    ngx_http_loop_detect_init,           /* postconfiguration */
    NULL,                                /* create main configuration */
    NULL,                                /* init main configuration */
    NULL,                                /* create server configuration */
    NULL,                                /* merge server configuration */
    ngx_http_loop_detect_create_conf,    /* create location configuration */
    ngx_http_loop_detect_merge_conf      /* merge location configuration */
};


ngx_module_t  ngx_http_loop_detect_module = {
    NGX_MODULE_V1,
    &ngx_http_loop_detect_module_ctx,    /* module context */
    ngx_http_loop_detect_commands,       /* module directives */
    NGX_HTTP_MODULE,                     /* module type */
    NULL,                                /* init master */
    NULL,                                /* init module */
    NULL,                                /* init process */
    NULL,                                /* init thread */
    NULL,                                /* exit thread */
    NULL,                                /* exit process */
    NULL,                                /* exit master */
    NGX_MODULE_V1_PADDING
};


static ngx_http_variable_t  ngx_http_loop_detect_vars[] = {

    { ngx_string("loop_detect_current_loops"), NULL,
      ngx_http_loop_detect_variable,
      NGX_HTTP_LOOP_DETECT_VARIABLE_CURRENT_LOOPS,
      0, 0 },

    { ngx_string("loop_detect_proxy_add_cdn_loop"), NULL,
      ngx_http_loop_detect_variable,
      NGX_HTTP_LOOP_DETECT_VARIABLE_PROXY_ADD_CDN_LOOP,
      0, 0 },

      ngx_http_null_variable
};


static ngx_int_t
ngx_http_loop_detect_add_variables(ngx_conf_t *cf)
{
    ngx_http_variable_t  *var, *v;

    for (v = ngx_http_loop_detect_vars; v->name.len; v++) {
        var = ngx_http_add_variable(cf, &v->name, v->flags);
        if (var == NULL) {
            return NGX_ERROR;
        }

        var->get_handler = v->get_handler;
        var->data = v->data;
    }

    return NGX_OK;
}


static void *
ngx_http_loop_detect_create_conf(ngx_conf_t *cf)
{
    ngx_http_loop_detect_conf_t  *llcf;

    llcf = ngx_pcalloc(cf->pool, sizeof(ngx_http_loop_detect_conf_t));
    if (llcf == NULL) {
        return NULL;
    }

    /*
     * set by ngx_pcalloc():
     *
     *     llcf->cdn_id = { 0, NULL };
     */

    llcf->enable = NGX_CONF_UNSET;
    llcf->status_code = NGX_CONF_UNSET_UINT;
    llcf->max_allow_loops = NGX_CONF_UNSET;
    llcf->http_cdn_loop_index = NGX_CONF_UNSET;

    return llcf;
}


static char *
ngx_http_loop_detect_merge_conf(ngx_conf_t *cf, void *parent, void *child)
{
    ngx_http_loop_detect_conf_t  *prev = parent;
    ngx_http_loop_detect_conf_t  *conf = child;

    ngx_conf_merge_value(conf->enable, prev->enable, 0);
    ngx_conf_merge_uint_value(conf->status_code, prev->status_code, 508);
    ngx_conf_merge_value(conf->max_allow_loops, prev->max_allow_loops, 10);
    ngx_conf_merge_str_value(conf->cdn_id, prev->cdn_id, "nginx");

    conf->http_cdn_loop_index = ngx_http_get_variable_index(cf,
        &ngx_http_cdn_loop_headers);
    if (conf->http_cdn_loop_index == NGX_ERROR) {
        ngx_conf_log_error(NGX_LOG_EMERG, cf, 0,
            "loop_detect: could not get variable index for $http_cdn_loop");
        return NGX_CONF_ERROR;
    }

    return NGX_CONF_OK;
}


static ngx_int_t
ngx_http_loop_detect_parse_cdn_info(u_char *start, size_t len, ngx_str_t cdn_id,
    ngx_int_t *current_loops)
{
    u_char         *pos, *last;
    ngx_int_t       loops;

    loops = 0;
    last = start + len;

    while (start < last && *start == ' ') {
        start++;
    }

    while (last > start && last[-1] == ' ') {
        last--;
    }

    pos = ngx_strlchr(start, last, ';');
    if (pos == NULL || pos == start || pos == last) {
        return NGX_ERROR;
    }

    if ((size_t) (pos - start) != cdn_id.len
        || ngx_strncasecmp(start, cdn_id.data, (size_t) (pos - start)) != 0)
    {
        return NGX_ERROR;
    }

    pos++;

    if (last - pos < 7) {
        return NGX_ERROR;
    }

    if (ngx_strncasecmp(pos, (u_char *) " loops=", 7) != 0) {
        return NGX_ERROR;
    }

    pos += 7;

    if (pos >= last) {
        return NGX_ERROR;
    }

    while (pos < last) {
        if (*pos < '0' || *pos > '9') {
            return NGX_ERROR;
        }

        loops = loops * 10 + (*pos - '0');

        pos++;
    }

    *current_loops = loops;

    return NGX_OK;
}


static ngx_int_t
ngx_http_loop_detect_parse_cdn_loop(ngx_http_request_t *r,
    ngx_http_loop_detect_ctx_t *ctx)
{
    u_char                       *start, *last, *pos, *comma;
    ngx_http_variable_value_t    *value;
    ngx_http_loop_detect_conf_t  *llcf;

    llcf = ngx_http_get_module_loc_conf(r, ngx_http_loop_detect_module);
    value = ngx_http_get_indexed_variable(r, llcf->http_cdn_loop_index);

    if (value == NULL || value->not_found || value->len == 0) {
        return NGX_OK;
    }

    start = value->data;
    last = start + value->len;

    for (pos = start; pos < last; pos = comma + 1) {
        comma = ngx_strlchr(pos, last, ',');
        if (comma == NULL) {
            comma = last;
        }

        if (ngx_http_loop_detect_parse_cdn_info(pos, comma - pos, llcf->cdn_id,
                                                &ctx->current_loops)
            != NGX_OK)
        {
            if (comma == last) {
                break;
            }

            continue;
        }

        if (pos != start) {
            ctx->before.data = start;
            ctx->before.len = pos - start - 1;

        } else if (comma < last) {
            comma++;

            while (comma < last && *comma == ' ') {
                comma++;
            }
        }

        ctx->after.data = comma;
        ctx->after.len = last - comma;
        break;
    }

    return NGX_OK;
}


static ngx_int_t
ngx_http_loop_detect_variable(ngx_http_request_t *r,
    ngx_http_variable_value_t *v, uintptr_t data)
{
    u_char                       *p, *last, count[NGX_INT_T_LEN];
    size_t                        len;
    ngx_http_loop_detect_ctx_t   *ctx;
    ngx_http_loop_detect_conf_t  *llcf;

    ctx = ngx_http_get_module_ctx(r, ngx_http_loop_detect_module);
    if (ctx == NULL) {
        ctx = ngx_pcalloc(r->pool, sizeof(ngx_http_loop_detect_ctx_t));
        if (ctx == NULL) {
            return NGX_ERROR;
        }

        ngx_http_set_ctx(r, ctx, ngx_http_loop_detect_module);

        if (ngx_http_loop_detect_parse_cdn_loop(r, ctx) != NGX_OK) {
            return NGX_ERROR;
        }
    }

    if (data == NGX_HTTP_LOOP_DETECT_VARIABLE_CURRENT_LOOPS) {

        v->data = ngx_palloc(r->pool, NGX_INT_T_LEN);
        if (v->data == NULL) {
            return NGX_ERROR;
        }

        v->len = ngx_sprintf(v->data, "%i", ctx->current_loops) - v->data;

    } else if (data == NGX_HTTP_LOOP_DETECT_VARIABLE_PROXY_ADD_CDN_LOOP) {

        llcf = ngx_http_get_module_loc_conf(r, ngx_http_loop_detect_module);

        last = ngx_sprintf(count, "%i", ctx->current_loops + 1);
        len = llcf->cdn_id.len + sizeof("; loops=") - 1 + (last - count);

        if (ctx->before.len || ctx->after.len) {
            len += sizeof(", ") - 1 + ctx->before.len + ctx->after.len;
        }

        p = ngx_pnalloc(r->pool, len);
        if (p == NULL) {
            return NGX_ERROR;
        }

        v->data = p;
        v->len = len;

        p = ngx_cpymem(p, llcf->cdn_id.data, llcf->cdn_id.len);
        p = ngx_cpymem(p, "; loops=", sizeof("; loops=") - 1);
        p = ngx_cpymem(p, count, last - count);

        if (ctx->before.len || ctx->after.len) {
            *p++ = ',';
            *p++ = ' ';

            if (ctx->before.len) {
                p = ngx_cpymem(p, ctx->before.data, ctx->before.len);
            }

            if (ctx->after.len) {
                ngx_memcpy(p, ctx->after.data, ctx->after.len);
            }
        }
    }

    v->valid = 1;
    v->no_cacheable = 0;
    v->not_found = 0;

    return NGX_OK;
}


static ngx_int_t
ngx_http_loop_detect_handler(ngx_http_request_t *r)
{
    ngx_http_loop_detect_conf_t  *llcf;
    ngx_http_loop_detect_ctx_t   *ctx;

    llcf = ngx_http_get_module_loc_conf(r, ngx_http_loop_detect_module);

    if (!llcf->enable) {
        return NGX_DECLINED;
    }

    ctx = ngx_http_get_module_ctx(r, ngx_http_loop_detect_module);
    if (ctx == NULL) {
        ctx = ngx_pcalloc(r->pool, sizeof(ngx_http_loop_detect_ctx_t));
        if (ctx == NULL) {
            return NGX_ERROR;
        }

        ngx_http_set_ctx(r, ctx, ngx_http_loop_detect_module);

        if (ngx_http_loop_detect_parse_cdn_loop(r, ctx) != NGX_OK) {
            return NGX_ERROR;
        }
    }

    if (ctx->current_loops > llcf->max_allow_loops) {
        ngx_log_error(NGX_LOG_ERR, r->connection->log, 0,
                      "loop_detect: request loops exceeded the limit, "
                      "current_loops: %i, max_allow_loops: %i",
                      ctx->current_loops, llcf->max_allow_loops);
        return llcf->status_code;
    }

    return NGX_DECLINED;
}


static ngx_int_t
ngx_http_loop_detect_init(ngx_conf_t *cf)
{
    ngx_http_handler_pt        *h;
    ngx_http_core_main_conf_t  *cmcf;

    cmcf = ngx_http_conf_get_module_main_conf(cf, ngx_http_core_module);

    h = ngx_array_push(&cmcf->phases[NGX_HTTP_ACCESS_PHASE].handlers);
    if (h == NULL) {
        return NGX_ERROR;
    }

    *h = ngx_http_loop_detect_handler;

    return NGX_OK;
}
