/* SPDX-License-Identifier: GPL-2.0-only */
enum { IMPORT_MAP_BYTES = 16 * 1024, IMPORT_MAP_ENTRIES = 48 };

struct import_mapping {
    char key[BROWSER_URL_BYTES];
    char target[BROWSER_URL_BYTES];
    char scope[BROWSER_URL_BYTES];
};

static bool url_specifier(const char *specifier)
{
    return strchr(specifier, ':') || specifier[0] == '/' ||
           !strncmp(specifier, "./", 2) || !strncmp(specifier, "../", 3);
}

static bool slash_suffix(const char *text)
{
    const size_t size = strlen(text);
    return size && text[size - 1] == '/';
}

static void read_mappings(struct script_run *run, JSContext *ctx, JSValueConst object, const char *scope)
{
    JSPropertyEnum *names = NULL;
    uint32_t count = 0;
    if (!JS_IsObject(object) ||
        JS_GetOwnPropertyNames(ctx, &names, &count, object, JS_GPN_STRING_MASK | JS_GPN_ENUM_ONLY) < 0)
        return;

    for (uint32_t i = 0; i < count && run->mapping_count < IMPORT_MAP_ENTRIES; ++i) {
        const char *key = JS_AtomToCString(ctx, names[i].atom);
        if (!key)
            break;
        struct import_mapping *entry = &run->mappings[run->mapping_count];
        bool valid = key[0] && strlen(key) < sizeof(entry->key);
        if (valid && url_specifier(key))
            valid = !resolve_page_link(run->module_base, key, entry->key, sizeof(entry->key));
        else if (valid)
            strcpy(entry->key, key);
        JS_FreeCString(ctx, key);
        if (!valid)
            continue;
        JSValue member = JS_GetProperty(ctx, object, names[i].atom);
        entry->target[0] = 0; /* Invalid addresses block this specifier as null does. */
        if (JS_IsString(member)) {
            const char *target = JS_ToCString(ctx, member);
            if (target && url_specifier(target) &&
                !resolve_page_link(run->module_base, target, entry->target, sizeof(entry->target)) &&
                slash_suffix(entry->key) && !slash_suffix(entry->target))
                entry->target[0] = 0;
            JS_FreeCString(ctx, target);
        }
        JS_FreeValue(ctx, member);
        strcpy(entry->scope, scope);
        ++run->mapping_count;
    }
    JS_FreePropertyEnum(ctx, names, count);
}

static void read_import_map(struct script_run *run, const char *json, size_t bytes)
{
    if (!json || !bytes || bytes > IMPORT_MAP_BYTES || !run->module_base[0])
        return;
    JSContext *ctx = run->context;
    JSValue map = JS_ParseJSON(ctx, json, bytes, "<importmap>");
    if (JS_IsException(map)) {
        free_exception(ctx);
        SCRIPT_LOG("import map JSON rejected");
        return;
    }
    if (!JS_IsObject(map)) {
        JS_FreeValue(ctx, map);
        return;
    }
    run->mappings = calloc(IMPORT_MAP_ENTRIES, sizeof(*run->mappings));
    if (run->mappings) {
        JSValue imports = JS_GetPropertyStr(ctx, map, "imports");
        read_mappings(run, ctx, imports, "");
        JS_FreeValue(ctx, imports);

        JSValue scopes = JS_GetPropertyStr(ctx, map, "scopes");
        JSPropertyEnum *names = NULL;
        uint32_t count = 0;
        if (JS_IsObject(scopes) &&
            JS_GetOwnPropertyNames(ctx, &names, &count, scopes, JS_GPN_STRING_MASK | JS_GPN_ENUM_ONLY) >= 0) {
            for (uint32_t i = 0; i < count && run->mapping_count < IMPORT_MAP_ENTRIES; ++i) {
                const char *key = JS_AtomToCString(ctx, names[i].atom);
                char scope[BROWSER_URL_BYTES];
                if (key && *key && !resolve_page_link(run->module_base, key, scope, sizeof(scope))) {
                    JSValue imports_in_scope = JS_GetProperty(ctx, scopes, names[i].atom);
                    read_mappings(run, ctx, imports_in_scope, scope);
                    JS_FreeValue(ctx, imports_in_scope);
                }
                JS_FreeCString(ctx, key);
            }
            JS_FreePropertyEnum(ctx, names, count);
        }
        JS_FreeValue(ctx, scopes);
    }
    JS_FreeValue(ctx, map);
}

static const struct import_mapping *find_mapping(const struct script_run *run, const char *parent,
                                                   const char *specifier)
{
    const struct import_mapping *best = NULL;
    size_t best_scope = 0, best_key = 0;
    for (unsigned i = 0; i < run->mapping_count; ++i) {
        const struct import_mapping *m = &run->mappings[i];
        const size_t scope = strlen(m->scope), key = strlen(m->key);
        if (scope && strcmp(parent, m->scope) && (!slash_suffix(m->scope) || strncmp(parent, m->scope, scope)))
            continue;
        if (strcmp(specifier, m->key) && (!slash_suffix(m->key) || strncmp(specifier, m->key, key)))
            continue;
        if (!best || scope > best_scope || (scope == best_scope && key > best_key)) {
            best = m;
            best_scope = scope;
            best_key = key;
        }
    }
    return best;
}
