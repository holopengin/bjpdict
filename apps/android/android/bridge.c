// JNI bridge between the Blood Android app services and the Kotlin/Java host
// shell (com.holopengin.instantjpdict.HostBridge). Strings cross as UTF-8
// byte buffers (query length with a smaller/empty buffer, then retry).
#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif

#include <jni.h>
#include <android/log.h>
#include <pthread.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define BJ_LOG_TAG "BjPdictBridge"

extern int32_t blood_android_register_view(uint64_t java_vm);
extern int32_t blood_android_catalog_import(const uint8_t *id, size_t id_len);
extern int32_t blood_android_catalog_remove(const uint8_t *id, size_t id_len);
extern int32_t blood_android_ocr_run(const uint8_t *payload, size_t len, uint64_t host, uint64_t token);
extern int32_t blood_android_ensure_gloss_index(void);
extern int32_t blood_android_manual_search(const uint8_t *query, size_t len, uint64_t token);

static JavaVM *g_vm = NULL;
static pthread_mutex_t g_vm_mu = PTHREAD_MUTEX_INITIALIZER;

static JNIEnv *bridge_env(bool *attached) {
    *attached = false;
    JavaVM *vm = NULL;
    pthread_mutex_lock(&g_vm_mu);
    vm = g_vm;
    pthread_mutex_unlock(&g_vm_mu);
    if (vm == NULL) return NULL;
    void *raw = NULL;
    jint rc = (*vm)->GetEnv(vm, &raw, JNI_VERSION_1_6);
    if (rc == JNI_OK) return (JNIEnv *)raw;
    if (rc == JNI_EDETACHED) {
        JNIEnv *env = NULL;
        if ((*vm)->AttachCurrentThread(vm, &env, NULL) == JNI_OK) {
            *attached = true;
            return env;
        }
    }
    return NULL;
}

static void bridge_leave(JavaVM *vm, bool attached) {
    if (vm != NULL && attached) (*vm)->DetachCurrentThread(vm);
}

static bool clear_exc(JNIEnv *env) {
    if (!(*env)->ExceptionCheck(env)) return false;
    (*env)->ExceptionClear(env);
    return true;
}

static jclass find_bridge_class(JNIEnv *env) {
    jclass local = (*env)->FindClass(env, "com/holopengin/instantjpdict/HostBridge");
    if (clear_exc(env) || local == NULL) return NULL;
    jclass global = (jclass)(*env)->NewGlobalRef(env, local);
    (*env)->DeleteLocalRef(env, local);
    return global;
}

// Per-thread cache implementing the Blood two-call read protocol without
// re-running side effects on the copy call.
static _Thread_local uint8_t *g_reply_buf = NULL;
static _Thread_local size_t g_reply_len = 0;
static _Thread_local bool g_reply_valid = false;

static void reply_clear(void) {
    free(g_reply_buf);
    g_reply_buf = NULL;
    g_reply_len = 0;
    g_reply_valid = false;
}

static size_t reply_store(uint8_t *data, size_t len) {
    reply_clear();
    if (data == NULL || len == 0) { free(data); return 0; }
    g_reply_buf = data;
    g_reply_len = len;
    g_reply_valid = true;
    return len;
}

static size_t reply_copy(uint8_t *out, size_t cap) {
    size_t len = g_reply_len;
    if (out != NULL && cap >= len) {
        if (len) memcpy(out, g_reply_buf, len);
        reply_clear();
    }
    return len;
}

static size_t reply_deliver(uint8_t *data, size_t len, uint8_t *out, size_t cap) {
    if (out == NULL || cap == 0) return reply_store(data, len);
    if (g_reply_valid) { free(data); return reply_copy(out, cap); }
    if (data != NULL && len > 0 && cap >= len) memcpy(out, data, len);
    free(data);
    return len;
}

static bool utf8_cont(uint8_t b) { return (b & 0xC0u) == 0x80u; }

static jstring new_jstring(JNIEnv *env, const uint8_t *bytes, size_t len) {
    if (bytes == NULL || len == 0) {
        return (*env)->NewString(env, (const jchar *)"", 0);
    }
    jchar *units = (jchar *)malloc((len + 1u) * sizeof(jchar));
    if (units == NULL) return NULL;
    size_t n = 0;
    size_t i = 0;
    while (i < len) {
        uint32_t cp = 0xFFFDu;
        size_t adv = 1;
        uint8_t b0 = bytes[i];
        if (b0 < 0x80u) {
            cp = b0;
        } else if ((b0 & 0xE0u) == 0xC0u && i + 1u < len && utf8_cont(bytes[i + 1u])) {
            cp = ((uint32_t)(b0 & 0x1Fu) << 6) | (uint32_t)(bytes[i + 1u] & 0x3Fu);
            adv = 2;
            if (cp < 0x80u) cp = 0xFFFDu;
        } else if ((b0 & 0xF0u) == 0xE0u && i + 2u < len &&
                   utf8_cont(bytes[i + 1u]) && utf8_cont(bytes[i + 2u])) {
            cp = ((uint32_t)(b0 & 0x0Fu) << 12) |
                 ((uint32_t)(bytes[i + 1u] & 0x3Fu) << 6) |
                 (uint32_t)(bytes[i + 2u] & 0x3Fu);
            adv = 3;
            if (cp < 0x800u || (cp >= 0xD800u && cp <= 0xDFFFu)) cp = 0xFFFDu;
        } else if ((b0 & 0xF8u) == 0xF0u && i + 3u < len &&
                   utf8_cont(bytes[i + 1u]) && utf8_cont(bytes[i + 2u]) &&
                   utf8_cont(bytes[i + 3u])) {
            cp = ((uint32_t)(b0 & 0x07u) << 18) |
                 ((uint32_t)(bytes[i + 1u] & 0x3Fu) << 12) |
                 ((uint32_t)(bytes[i + 2u] & 0x3Fu) << 6) |
                 (uint32_t)(bytes[i + 3u] & 0x3Fu);
            adv = 4;
            if (cp < 0x10000u || cp > 0x10FFFFu) cp = 0xFFFDu;
        }
        i += adv;
        if (cp <= 0xFFFFu) {
            units[n++] = (jchar)cp;
        } else {
            cp -= 0x10000u;
            units[n++] = (jchar)(0xD800u | (cp >> 10));
            units[n++] = (jchar)(0xDC00u | (cp & 0x3FFu));
        }
    }
    jstring out = (*env)->NewString(env, units, (jsize)n);
    free(units);
    return out;
}

static size_t utf8_put(uint8_t *out, size_t at, uint32_t cp) {
    if (cp <= 0x7Fu) {
        out[at] = (uint8_t)cp;
        return at + 1u;
    }
    if (cp <= 0x7FFu) {
        out[at] = (uint8_t)(0xC0u | (cp >> 6));
        out[at + 1u] = (uint8_t)(0x80u | (cp & 0x3Fu));
        return at + 2u;
    }
    if (cp <= 0xFFFFu) {
        out[at] = (uint8_t)(0xE0u | (cp >> 12));
        out[at + 1u] = (uint8_t)(0x80u | ((cp >> 6) & 0x3Fu));
        out[at + 2u] = (uint8_t)(0x80u | (cp & 0x3Fu));
        return at + 3u;
    }
    out[at] = (uint8_t)(0xF0u | (cp >> 18));
    out[at + 1u] = (uint8_t)(0x80u | ((cp >> 12) & 0x3Fu));
    out[at + 2u] = (uint8_t)(0x80u | ((cp >> 6) & 0x3Fu));
    out[at + 3u] = (uint8_t)(0x80u | (cp & 0x3Fu));
    return at + 4u;
}

static uint8_t *jstring_to_utf8_alloc(JNIEnv *env, jstring value, size_t *out_len) {
    if (out_len) *out_len = 0;
    if (value == NULL) return NULL;
    jsize n = (*env)->GetStringLength(env, value);
    if (n <= 0) return NULL;
    const jchar *units = (*env)->GetStringChars(env, value, NULL);
    if (units == NULL) {
        clear_exc(env);
        return NULL;
    }
    uint8_t *buf = (uint8_t *)malloc((size_t)n * 3u + 1u);
    if (buf == NULL) {
        (*env)->ReleaseStringChars(env, value, units);
        return NULL;
    }
    size_t len = 0;
    jsize i = 0;
    while (i < n) {
        uint32_t cp = units[i++];
        if (cp >= 0xD800u && cp <= 0xDBFFu && i < n && units[i] >= 0xDC00u && units[i] <= 0xDFFFu) {
            uint32_t lo = units[i++];
            cp = 0x10000u + (((cp - 0xD800u) << 10) | (lo - 0xDC00u));
        } else if (cp >= 0xD800u && cp <= 0xDFFFu) {
            cp = 0xFFFDu;
        }
        len = utf8_put(buf, len, cp);
    }
    (*env)->ReleaseStringChars(env, value, units);
    if (out_len) *out_len = len;
    return buf;
}

static uint8_t *jbytearray_to_alloc(JNIEnv *env, jbyteArray arr, size_t *out_len) {
    if (out_len) *out_len = 0;
    if (arr == NULL) return NULL;
    jsize len = (*env)->GetArrayLength(env, arr);
    if (len <= 0) return NULL;
    uint8_t *buf = (uint8_t *)malloc((size_t)len);
    if (buf == NULL) return NULL;
    (*env)->GetByteArrayRegion(env, arr, 0, len, (jbyte *)buf);
    if (clear_exc(env)) {
        free(buf);
        return NULL;
    }
    if (out_len) *out_len = (size_t)len;
    return buf;
}

static size_t deliver_jstring(JNIEnv *env, jstring value, uint8_t *out, size_t cap) {
    size_t len = 0;
    uint8_t *buf = jstring_to_utf8_alloc(env, value, &len);
    return reply_deliver(buf, len, out, cap);
}

static size_t deliver_jbytes(JNIEnv *env, jbyteArray arr, uint8_t *out, size_t cap) {
    size_t len = 0;
    uint8_t *buf = jbytearray_to_alloc(env, arr, &len);
    return reply_deliver(buf, len, out, cap);
}

static size_t bridge_call_string(const char *method, const char *sig,
                                 jvalue *args, int nargs, uint8_t *out, size_t cap) {
    bool query = (out == NULL || cap == 0);
    if (!query && g_reply_valid) return reply_copy(out, cap);
    if (query) reply_clear();
    bool attached = false;
    JNIEnv *env = bridge_env(&attached);
    if (env == NULL) return 0;
    JavaVM *vm = NULL;
    (*env)->GetJavaVM(env, &vm);
    jclass cls = find_bridge_class(env);
    size_t result = 0;
    if (cls != NULL) {
        jmethodID mid = (*env)->GetStaticMethodID(env, cls, method, sig);
        if (!clear_exc(env) && mid != NULL) {
            jobject value = NULL;
            if (nargs == 0) value = (*env)->CallStaticObjectMethod(env, cls, mid);
            else value = (*env)->CallStaticObjectMethodA(env, cls, mid, args);
            if (!clear_exc(env) && value != NULL) {
                if (strcmp(sig, "()[B") == 0 || strstr(sig, ")[B") != NULL) {
                    result = deliver_jbytes(env, (jbyteArray)value, out, cap);
                } else {
                    result = deliver_jstring(env, (jstring)value, out, cap);
                }
                (*env)->DeleteLocalRef(env, value);
            }
        }
        (*env)->DeleteGlobalRef(env, cls);
    }
    bridge_leave(vm, attached);
    return result;
}

static jboolean jni_catalog_verify_import(JNIEnv *env, jclass cls, jstring jid) {
    (void)cls;
    if (jid == NULL) return JNI_FALSE;
    size_t len = 0;
    uint8_t *utf = jstring_to_utf8_alloc(env, jid, &len);
    uint8_t empty = 0;
    if (utf == NULL) utf = &empty;
    jint ok = blood_android_catalog_import(utf, len);
    if (utf != &empty) free(utf);
    return ok != 0 ? JNI_TRUE : JNI_FALSE;
}

static jboolean jni_catalog_remove(JNIEnv *env, jclass cls, jstring jid) {
    (void)cls;
    if (jid == NULL) return JNI_FALSE;
    size_t len = 0;
    uint8_t *utf = jstring_to_utf8_alloc(env, jid, &len);
    uint8_t empty = 0;
    if (utf == NULL) utf = &empty;
    jint ok = blood_android_catalog_remove(utf, len);
    if (utf != &empty) free(utf);
    return ok != 0 ? JNI_TRUE : JNI_FALSE;
}

static jboolean jni_ensure_gloss_index(JNIEnv *env, jclass cls) {
    (void)env;
    (void)cls;
    return blood_android_ensure_gloss_index() != 0 ? JNI_TRUE : JNI_FALSE;
}

static jboolean jni_manual_search(JNIEnv *env, jclass cls, jstring query, jlong token) {
    (void)cls;
    size_t len = 0;
    uint8_t *utf = query != NULL ? jstring_to_utf8_alloc(env, query, &len) : NULL;
    uint8_t empty = 0;
    if (utf == NULL) utf = &empty;
    jint ok = blood_android_manual_search(utf, len, (uint64_t)token);
    if (utf != &empty) free(utf);
    return ok != 0 ? JNI_TRUE : JNI_FALSE;
}

static jint jni_ocr_run(JNIEnv *env, jclass cls, jbyteArray payload, jlong host, jlong token) {
    (void)cls;
    if (payload == NULL) return 0;
    jsize len = (*env)->GetArrayLength(env, payload);
    if (len <= 0) return 0;
    jbyte *bytes = (*env)->GetByteArrayElements(env, payload, NULL);
    if (bytes == NULL) return 0;
    jint result = blood_android_ocr_run((const uint8_t *)bytes, (size_t)len, (uint64_t)host, (uint64_t)token);
    (*env)->ReleaseByteArrayElements(env, payload, bytes, JNI_ABORT);
    return result;
}

static void register_host_bridge(void) {
    bool attached = false;
    JNIEnv *env = bridge_env(&attached);
    if (env == NULL) return;
    JavaVM *vm = NULL;
    (*env)->GetJavaVM(env, &vm);
    jclass cls = (*env)->FindClass(env, "com/holopengin/instantjpdict/HostBridge");
    if (!clear_exc(env) && cls != NULL) {
        const JNINativeMethod methods[] = {
            {"nativeCatalogVerifyImport", "(Ljava/lang/String;)Z", (void *)jni_catalog_verify_import},
            {"nativeCatalogRemove", "(Ljava/lang/String;)Z", (void *)jni_catalog_remove},
            {"nativeOcrRun", "([BJJ)I", (void *)jni_ocr_run},
            {"nativeEnsureGlossIndex", "()Z", (void *)jni_ensure_gloss_index},
            {"nativeManualSearch", "(Ljava/lang/String;J)Z", (void *)jni_manual_search},
        };
        if (!clear_exc(env)) {
            (*env)->RegisterNatives(env, cls, methods, sizeof(methods) / sizeof(methods[0]));
            (void)clear_exc(env);
        }
        (*env)->DeleteLocalRef(env, cls);
    }
    bridge_leave(vm, attached);
}

int32_t bj_android_init_vm(uint64_t java_vm) {
    pthread_mutex_lock(&g_vm_mu);
    g_vm = (JavaVM *)(uintptr_t)java_vm;
    pthread_mutex_unlock(&g_vm_mu);
    jint rc = blood_android_register_view(java_vm);
    register_host_bridge();
    return rc;
}

size_t bj_android_data_dir(uint8_t *out, size_t cap) {
    return bridge_call_string("filesDir", "()Ljava/lang/String;", NULL, 0, out, cap);
}

size_t bj_android_asset_dir(uint8_t *out, size_t cap) {
    return bridge_call_string("assetsDir", "()Ljava/lang/String;", NULL, 0, out, cap);
}

size_t bj_android_read_asset(const uint8_t *path, size_t path_len, uint8_t *out, size_t cap) {
    bool query = (out == NULL || cap == 0);
    if (!query && g_reply_valid) return reply_copy(out, cap);
    if (query) reply_clear();
    bool attached = false;
    JNIEnv *env = bridge_env(&attached);
    if (env == NULL) return 0;
    JavaVM *vm = NULL;
    (*env)->GetJavaVM(env, &vm);
    size_t result = 0;
    jclass cls = find_bridge_class(env);
    if (cls != NULL) {
        jmethodID mid = (*env)->GetStaticMethodID(env, cls, "readAsset", "(Ljava/lang/String;)[B");
        if (!clear_exc(env) && mid != NULL) {
            jstring jpath = new_jstring(env, path, path_len);
            if (jpath != NULL) {
                jbyteArray arr = (jbyteArray)(*env)->CallStaticObjectMethod(env, cls, mid, jpath);
                (*env)->DeleteLocalRef(env, jpath);
                if (!clear_exc(env) && arr != NULL) {
                    result = deliver_jbytes(env, arr, out, cap);
                    (*env)->DeleteLocalRef(env, arr);
                }
            }
        }
        (*env)->DeleteGlobalRef(env, cls);
    }
    bridge_leave(vm, attached);
    return result;
}

size_t bj_android_clipboard_read(uint8_t *out, size_t cap) {
    return bridge_call_string("clipboardRead", "()Ljava/lang/String;", NULL, 0, out, cap);
}

size_t bj_android_launch_text(uint8_t *out, size_t cap) {
    return bridge_call_string("launchText", "()Ljava/lang/String;", NULL, 0, out, cap);
}

size_t bj_android_pick_file(const uint8_t *title, size_t title_len,
                            const uint8_t *ext_csv, size_t ext_len,
                            uint8_t *out, size_t cap) {
    bool query = (out == NULL || cap == 0);
    if (!query && g_reply_valid) return reply_copy(out, cap);
    if (query) reply_clear();
    bool attached = false;
    JNIEnv *env = bridge_env(&attached);
    if (env == NULL) return 0;
    JavaVM *vm = NULL;
    (*env)->GetJavaVM(env, &vm);
    size_t result = 0;
    jclass cls = find_bridge_class(env);
    if (cls != NULL) {
        jmethodID mid = (*env)->GetStaticMethodID(env, cls, "pickFile", "(Ljava/lang/String;Ljava/lang/String;)Ljava/lang/String;");
        if (!clear_exc(env) && mid != NULL) {
            jstring jt = new_jstring(env, title, title_len);
            jstring je = new_jstring(env, ext_csv, ext_len);
            jstring value = (jstring)(*env)->CallStaticObjectMethod(env, cls, mid, jt, je);
            (*env)->DeleteLocalRef(env, jt);
            (*env)->DeleteLocalRef(env, je);
            if (!clear_exc(env) && value != NULL) {
                result = deliver_jstring(env, value, out, cap);
                (*env)->DeleteLocalRef(env, value);
            }
        }
        (*env)->DeleteGlobalRef(env, cls);
    }
    bridge_leave(vm, attached);
    return result;
}

size_t bj_android_save_file(const uint8_t *default_name, size_t name_len,
                            const uint8_t *ext_csv, size_t ext_len,
                            uint8_t *out, size_t cap) {
    bool query = (out == NULL || cap == 0);
    if (!query && g_reply_valid) return reply_copy(out, cap);
    if (query) reply_clear();
    bool attached = false;
    JNIEnv *env = bridge_env(&attached);
    if (env == NULL) return 0;
    JavaVM *vm = NULL;
    (*env)->GetJavaVM(env, &vm);
    size_t result = 0;
    jclass cls = find_bridge_class(env);
    if (cls != NULL) {
        jmethodID mid = (*env)->GetStaticMethodID(env, cls, "saveFile", "(Ljava/lang/String;Ljava/lang/String;)Ljava/lang/String;");
        if (!clear_exc(env) && mid != NULL) {
            jstring jn = new_jstring(env, default_name, name_len);
            jstring je = new_jstring(env, ext_csv, ext_len);
            jstring value = (jstring)(*env)->CallStaticObjectMethod(env, cls, mid, jn, je);
            (*env)->DeleteLocalRef(env, jn);
            (*env)->DeleteLocalRef(env, je);
            if (!clear_exc(env) && value != NULL) {
                result = deliver_jstring(env, value, out, cap);
                (*env)->DeleteLocalRef(env, value);
            }
        }
        (*env)->DeleteGlobalRef(env, cls);
    }
    bridge_leave(vm, attached);
    return result;
}

int32_t bj_android_clipboard_write(const uint8_t *label, size_t label_len,
                                   const uint8_t *value, size_t value_len) {
    bool attached = false;
    JNIEnv *env = bridge_env(&attached);
    if (env == NULL) return 0;
    JavaVM *vm = NULL;
    (*env)->GetJavaVM(env, &vm);
    jint ok = 0;
    jclass cls = find_bridge_class(env);
    if (cls != NULL) {
        jmethodID mid = (*env)->GetStaticMethodID(env, cls, "clipboardWrite", "(Ljava/lang/String;Ljava/lang/String;)V");
        if (!clear_exc(env) && mid != NULL) {
            jstring jl = new_jstring(env, label, label_len);
            jstring jv = new_jstring(env, value, value_len);
            (*env)->CallStaticVoidMethod(env, cls, mid, jl, jv);
            (*env)->DeleteLocalRef(env, jl);
            (*env)->DeleteLocalRef(env, jv);
            if (!clear_exc(env)) ok = 1;
        }
        (*env)->DeleteGlobalRef(env, cls);
    }
    bridge_leave(vm, attached);
    return ok;
}

int32_t bj_android_fetch(const uint8_t *url, size_t url_len,
                         const uint8_t *dest, size_t dest_len) {
    bool attached = false;
    JNIEnv *env = bridge_env(&attached);
    if (env == NULL) return 0;
    JavaVM *vm = NULL;
    (*env)->GetJavaVM(env, &vm);
    jint ok = 0;
    jclass cls = find_bridge_class(env);
    if (cls != NULL) {
        jmethodID mid = (*env)->GetStaticMethodID(env, cls, "fetch", "(Ljava/lang/String;Ljava/lang/String;)Z");
        if (!clear_exc(env) && mid != NULL) {
            jstring ju = new_jstring(env, url, url_len);
            jstring jd = new_jstring(env, dest, dest_len);
            ok = (*env)->CallStaticBooleanMethod(env, cls, mid, ju, jd);
            (*env)->DeleteLocalRef(env, ju);
            (*env)->DeleteLocalRef(env, jd);
            if (clear_exc(env)) ok = 0;
        }
        (*env)->DeleteGlobalRef(env, cls);
    }
    bridge_leave(vm, attached);
    return ok;
}

int32_t bj_android_start_fetch(const uint8_t *id, size_t id_len,
                               const uint8_t *url, size_t url_len,
                               const uint8_t *dest, size_t dest_len,
                               uint64_t expected_bytes) {
    bool attached = false;
    JNIEnv *env = bridge_env(&attached);
    if (env == NULL) return 0;
    JavaVM *vm = NULL;
    (*env)->GetJavaVM(env, &vm);
    jint ok = 0;
    jclass cls = find_bridge_class(env);
    if (cls != NULL) {
        jmethodID mid = (*env)->GetStaticMethodID(env, cls, "startCatalogFetch",
            "(Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;J)Z");
        if (!clear_exc(env) && mid != NULL) {
            jstring ji = new_jstring(env, id, id_len);
            jstring ju = new_jstring(env, url, url_len);
            jstring jd = new_jstring(env, dest, dest_len);
            ok = (*env)->CallStaticBooleanMethod(env, cls, mid, ji, ju, jd, (jlong)expected_bytes);
            (*env)->DeleteLocalRef(env, ji);
            (*env)->DeleteLocalRef(env, ju);
            (*env)->DeleteLocalRef(env, jd);
            if (clear_exc(env)) ok = 0;
        }
        (*env)->DeleteGlobalRef(env, cls);
    }
    bridge_leave(vm, attached);
    return ok;
}

int32_t bj_android_start_catalog_import(const uint8_t *id, size_t id_len) {
    bool attached = false;
    JNIEnv *env = bridge_env(&attached);
    if (env == NULL) return 0;
    JavaVM *vm = NULL;
    (*env)->GetJavaVM(env, &vm);
    jint ok = 0;
    jclass cls = find_bridge_class(env);
    if (cls != NULL) {
        jmethodID mid = (*env)->GetStaticMethodID(env, cls, "startCatalogImport", "(Ljava/lang/String;)Z");
        if (!clear_exc(env) && mid != NULL) {
            jstring ji = new_jstring(env, id, id_len);
            ok = (*env)->CallStaticBooleanMethod(env, cls, mid, ji);
            (*env)->DeleteLocalRef(env, ji);
            if (clear_exc(env)) ok = 0;
        }
        (*env)->DeleteGlobalRef(env, cls);
    }
    bridge_leave(vm, attached);
    return ok;
}

int32_t bj_android_start_catalog_remove(const uint8_t *id, size_t id_len) {
    bool attached = false;
    JNIEnv *env = bridge_env(&attached);
    if (env == NULL) return 0;
    JavaVM *vm = NULL;
    (*env)->GetJavaVM(env, &vm);
    jint ok = 0;
    jclass cls = find_bridge_class(env);
    if (cls != NULL) {
        jmethodID mid = (*env)->GetStaticMethodID(env, cls, "startCatalogRemove", "(Ljava/lang/String;)Z");
        if (!clear_exc(env) && mid != NULL) {
            jstring ji = new_jstring(env, id, id_len);
            ok = (*env)->CallStaticBooleanMethod(env, cls, mid, ji);
            (*env)->DeleteLocalRef(env, ji);
            if (clear_exc(env)) ok = 0;
        }
        (*env)->DeleteGlobalRef(env, cls);
    }
    bridge_leave(vm, attached);
    return ok;
}

int32_t bj_android_catalog_progress(const uint8_t *id, size_t id_len,
                                    const uint8_t *phase, size_t phase_len,
                                    uint32_t progress_bits) {
    bool attached = false;
    JNIEnv *env = bridge_env(&attached);
    if (env == NULL) return 0;
    JavaVM *vm = NULL;
    (*env)->GetJavaVM(env, &vm);
    jint ok = 0;
    jclass cls = find_bridge_class(env);
    if (cls != NULL) {
        jmethodID mid = (*env)->GetStaticMethodID(env, cls, "catalogProgress",
            "(Ljava/lang/String;Ljava/lang/String;F)Z");
        if (!clear_exc(env) && mid != NULL) {
            jstring ji = new_jstring(env, id, id_len);
            jstring jp = new_jstring(env, phase, phase_len);
            jfloat progress = 0.0f;
            memcpy(&progress, &progress_bits, sizeof(progress));
            ok = (*env)->CallStaticBooleanMethod(env, cls, mid, ji, jp, progress);
            (*env)->DeleteLocalRef(env, ji);
            (*env)->DeleteLocalRef(env, jp);
            if (clear_exc(env)) ok = 0;
        }
        (*env)->DeleteGlobalRef(env, cls);
    }
    bridge_leave(vm, attached);
    return ok;
}

int32_t bj_android_catalog_done(const uint8_t *id, size_t id_len,
                                int32_t status, const uint8_t *message, size_t msg_len) {
    bool attached = false;
    JNIEnv *env = bridge_env(&attached);
    if (env == NULL) return 0;
    JavaVM *vm = NULL;
    (*env)->GetJavaVM(env, &vm);
    jint ok = 0;
    jclass cls = find_bridge_class(env);
    if (cls != NULL) {
        jmethodID mid = (*env)->GetStaticMethodID(env, cls, "catalogDone",
            "(Ljava/lang/String;ILjava/lang/String;)Z");
        if (!clear_exc(env) && mid != NULL) {
            jstring ji = new_jstring(env, id, id_len);
            jstring jm = new_jstring(env, message, msg_len);
            ok = (*env)->CallStaticBooleanMethod(env, cls, mid, ji, (jint)status, jm);
            (*env)->DeleteLocalRef(env, ji);
            (*env)->DeleteLocalRef(env, jm);
            if (clear_exc(env)) ok = 0;
        }
        (*env)->DeleteGlobalRef(env, cls);
    }
    bridge_leave(vm, attached);
    return ok;
}

size_t bj_android_decode_file(const uint8_t *path, size_t path_len, uint8_t *out, size_t cap) {
    bool query = (out == NULL || cap == 0);
    if (!query && g_reply_valid) return reply_copy(out, cap);
    if (query) reply_clear();
    bool attached = false;
    JNIEnv *env = bridge_env(&attached);
    if (env == NULL) return 0;
    JavaVM *vm = NULL;
    (*env)->GetJavaVM(env, &vm);
    size_t result = 0;
    jclass cls = find_bridge_class(env);
    if (cls != NULL) {
        jmethodID mid = (*env)->GetStaticMethodID(env, cls, "decodeFile", "(Ljava/lang/String;)[B");
        if (!clear_exc(env) && mid != NULL) {
            jstring jp = new_jstring(env, path, path_len);
            jbyteArray arr = (jbyteArray)(*env)->CallStaticObjectMethod(env, cls, mid, jp);
            (*env)->DeleteLocalRef(env, jp);
            if (!clear_exc(env) && arr != NULL) {
                result = deliver_jbytes(env, arr, out, cap);
                (*env)->DeleteLocalRef(env, arr);
            }
        }
        (*env)->DeleteGlobalRef(env, cls);
    }
    bridge_leave(vm, attached);
    return result;
}

size_t bj_android_capture(uint8_t *out, size_t cap) {
    return bridge_call_string("captureFrame", "()[B", NULL, 0, out, cap);
}

int32_t bj_android_open_url(const uint8_t *url, size_t url_len) {
    bool attached = false;
    JNIEnv *env = bridge_env(&attached);
    if (env == NULL) return 0;
    JavaVM *vm = NULL;
    (*env)->GetJavaVM(env, &vm);
    jint ok = 0;
    jclass cls = find_bridge_class(env);
    if (cls != NULL) {
        jmethodID mid = (*env)->GetStaticMethodID(env, cls, "openUrl", "(Ljava/lang/String;)Z");
        if (!clear_exc(env) && mid != NULL) {
            jstring ju = new_jstring(env, url, url_len);
            ok = (*env)->CallStaticBooleanMethod(env, cls, mid, ju);
            (*env)->DeleteLocalRef(env, ju);
            if (clear_exc(env)) ok = 0;
        }
        (*env)->DeleteGlobalRef(env, cls);
    }
    bridge_leave(vm, attached);
    return ok;
}

int32_t bj_android_open_accessibility(void) {
    bool attached = false;
    JNIEnv *env = bridge_env(&attached);
    if (env == NULL) return 0;
    JavaVM *vm = NULL;
    (*env)->GetJavaVM(env, &vm);
    jint ok = 0;
    jclass cls = find_bridge_class(env);
    if (cls != NULL) {
        jmethodID mid = (*env)->GetStaticMethodID(env, cls, "openAccessibilitySettings", "()Z");
        if (!clear_exc(env) && mid != NULL) {
            ok = (*env)->CallStaticBooleanMethod(env, cls, mid);
            if (clear_exc(env)) ok = 0;
        }
        (*env)->DeleteGlobalRef(env, cls);
    }
    bridge_leave(vm, attached);
    return ok;
}

int32_t bj_android_start_gloss_index(void) {
    bool attached = false;
    JNIEnv *env = bridge_env(&attached);
    if (env == NULL) return 0;
    JavaVM *vm = NULL;
    (*env)->GetJavaVM(env, &vm);
    jint ok = 0;
    jclass cls = find_bridge_class(env);
    if (cls != NULL) {
        jmethodID mid = (*env)->GetStaticMethodID(env, cls, "startGlossIndex", "()Z");
        if (!clear_exc(env) && mid != NULL) {
            ok = (*env)->CallStaticBooleanMethod(env, cls, mid);
            if (clear_exc(env)) ok = 0;
        }
        (*env)->DeleteGlobalRef(env, cls);
    }
    bridge_leave(vm, attached);
    return ok;
}

int32_t bj_android_start_manual_search(const uint8_t *query, size_t query_len, uint64_t token) {
    bool attached = false;
    JNIEnv *env = bridge_env(&attached);
    if (env == NULL) return 0;
    JavaVM *vm = NULL;
    (*env)->GetJavaVM(env, &vm);
    jint ok = 0;
    jclass cls = find_bridge_class(env);
    if (cls != NULL) {
        jmethodID mid = (*env)->GetStaticMethodID(env, cls, "startManualSearch",
            "(Ljava/lang/String;J)Z");
        if (!clear_exc(env) && mid != NULL) {
            jstring jq = new_jstring(env, query, query_len);
            if (!clear_exc(env) && jq != NULL) {
                ok = (*env)->CallStaticBooleanMethod(env, cls, mid, jq, (jlong)token);
                (*env)->DeleteLocalRef(env, jq);
                if (clear_exc(env)) ok = 0;
            }
        }
        (*env)->DeleteGlobalRef(env, cls);
    }
    bridge_leave(vm, attached);
    return ok;
}

int32_t bj_android_manual_done(const uint8_t *payload, size_t len) {
    if (payload == NULL || len == 0u || len > (size_t)INT32_MAX) return 0;
    bool attached = false;
    JNIEnv *env = bridge_env(&attached);
    if (env == NULL) return 0;
    JavaVM *vm = NULL;
    (*env)->GetJavaVM(env, &vm);
    jint ok = 0;
    jclass cls = find_bridge_class(env);
    if (cls != NULL) {
        jmethodID mid = (*env)->GetStaticMethodID(env, cls, "manualSearchDone", "([B)Z");
        if (!clear_exc(env) && mid != NULL) {
            jbyteArray arr = (*env)->NewByteArray(env, (jsize)len);
            if (!clear_exc(env) && arr != NULL) {
                (*env)->SetByteArrayRegion(env, arr, 0, (jsize)len, (const jbyte *)payload);
                if (!clear_exc(env)) {
                    ok = (*env)->CallStaticBooleanMethod(env, cls, mid, arr);
                    if (clear_exc(env)) ok = 0;
                }
                (*env)->DeleteLocalRef(env, arr);
            }
        }
        (*env)->DeleteGlobalRef(env, cls);
    }
    bridge_leave(vm, attached);
    return ok;
}

int32_t bj_android_share_rotate(int32_t clockwise) {
    bool attached = false;
    JNIEnv *env = bridge_env(&attached);
    if (env == NULL) return 0;
    JavaVM *vm = NULL;
    (*env)->GetJavaVM(env, &vm);
    jint ok = 0;
    jclass cls = find_bridge_class(env);
    if (cls != NULL) {
        jmethodID mid = (*env)->GetStaticMethodID(env, cls, "shareRotate", "(Z)Z");
        if (!clear_exc(env) && mid != NULL) {
            ok = (*env)->CallStaticBooleanMethod(env, cls, mid, clockwise != 0 ? JNI_TRUE : JNI_FALSE);
            if (clear_exc(env)) ok = 0;
        }
        (*env)->DeleteGlobalRef(env, cls);
    }
    bridge_leave(vm, attached);
    return ok;
}

int32_t bj_android_open_feedback(void) {
    bool attached = false;
    JNIEnv *env = bridge_env(&attached);
    if (env == NULL) return 0;
    JavaVM *vm = NULL;
    (*env)->GetJavaVM(env, &vm);
    jint ok = 0;
    jclass cls = find_bridge_class(env);
    if (cls != NULL) {
        jmethodID mid = (*env)->GetStaticMethodID(env, cls, "openFeedback", "()Z");
        if (!clear_exc(env) && mid != NULL) {
            ok = (*env)->CallStaticBooleanMethod(env, cls, mid);
            if (clear_exc(env)) ok = 0;
        }
        (*env)->DeleteGlobalRef(env, cls);
    }
    bridge_leave(vm, attached);
    return ok;
}

int32_t bj_android_share_text(const uint8_t *text, size_t text_len) {
    bool attached = false;
    JNIEnv *env = bridge_env(&attached);
    if (env == NULL) return 0;
    JavaVM *vm = NULL;
    (*env)->GetJavaVM(env, &vm);
    jint ok = 0;
    jclass cls = find_bridge_class(env);
    if (cls != NULL) {
        jmethodID mid = (*env)->GetStaticMethodID(env, cls, "shareText", "(Ljava/lang/String;)Z");
        if (!clear_exc(env) && mid != NULL) {
            jstring jt = new_jstring(env, text, text_len);
            ok = (*env)->CallStaticBooleanMethod(env, cls, mid, jt);
            (*env)->DeleteLocalRef(env, jt);
            if (clear_exc(env)) ok = 0;
        }
        (*env)->DeleteGlobalRef(env, cls);
    }
    bridge_leave(vm, attached);
    return ok;
}

int32_t bj_android_finish(void) {
    bool attached = false;
    JNIEnv *env = bridge_env(&attached);
    if (env == NULL) return 0;
    JavaVM *vm = NULL;
    (*env)->GetJavaVM(env, &vm);
    jint ok = 0;
    jclass cls = find_bridge_class(env);
    if (cls != NULL) {
        jmethodID mid = (*env)->GetStaticMethodID(env, cls, "finishActivity", "()Z");
        if (!clear_exc(env) && mid != NULL) {
            ok = (*env)->CallStaticBooleanMethod(env, cls, mid);
            if (clear_exc(env)) ok = 0;
        }
        (*env)->DeleteGlobalRef(env, cls);
    }
    bridge_leave(vm, attached);
    return ok;
}

int32_t bj_android_launch_kind(void) {
    bool attached = false;
    JNIEnv *env = bridge_env(&attached);
    if (env == NULL) return 0;
    JavaVM *vm = NULL;
    (*env)->GetJavaVM(env, &vm);
    jint kind = 0;
    jclass cls = find_bridge_class(env);
    if (cls != NULL) {
        jmethodID mid = (*env)->GetStaticMethodID(env, cls, "launchKind", "()I");
        if (!clear_exc(env) && mid != NULL) {
            kind = (*env)->CallStaticIntMethod(env, cls, mid);
            if (clear_exc(env)) kind = 0;
        }
        (*env)->DeleteGlobalRef(env, cls);
    }
    bridge_leave(vm, attached);
    return kind;
}

int32_t bj_android_close_overlay(void) {
    bool attached = false;
    JNIEnv *env = bridge_env(&attached);
    if (env == NULL) return 0;
    JavaVM *vm = NULL;
    (*env)->GetJavaVM(env, &vm);
    jint ok = 0;
    jclass cls = find_bridge_class(env);
    if (cls != NULL) {
        jmethodID mid = (*env)->GetStaticMethodID(env, cls, "closeOverlay", "()Z");
        if (!clear_exc(env) && mid != NULL) {
            ok = (*env)->CallStaticBooleanMethod(env, cls, mid);
            if (clear_exc(env)) ok = 0;
        }
        (*env)->DeleteGlobalRef(env, cls);
    }
    bridge_leave(vm, attached);
    return ok;
}

int32_t bj_android_open_camera(void) {
    bool attached = false;
    JNIEnv *env = bridge_env(&attached);
    if (env == NULL) return 0;
    JavaVM *vm = NULL;
    (*env)->GetJavaVM(env, &vm);
    jint ok = 0;
    jclass cls = find_bridge_class(env);
    if (cls != NULL) {
        jmethodID mid = (*env)->GetStaticMethodID(env, cls, "openCamera", "()Z");
        if (!clear_exc(env) && mid != NULL) {
            ok = (*env)->CallStaticBooleanMethod(env, cls, mid);
            if (clear_exc(env)) ok = 0;
        }
        (*env)->DeleteGlobalRef(env, cls);
    }
    bridge_leave(vm, attached);
    return ok;
}

int32_t bj_android_commit_save(const uint8_t *path, size_t path_len) {
    bool attached = false;
    JNIEnv *env = bridge_env(&attached);
    if (env == NULL) return 0;
    JavaVM *vm = NULL;
    (*env)->GetJavaVM(env, &vm);
    jint ok = 0;
    jclass cls = find_bridge_class(env);
    if (cls != NULL) {
        jmethodID mid = (*env)->GetStaticMethodID(env, cls, "commitSave", "(Ljava/lang/String;)Z");
        if (!clear_exc(env) && mid != NULL) {
            jstring jp = new_jstring(env, path, path_len);
            ok = (*env)->CallStaticBooleanMethod(env, cls, mid, jp);
            (*env)->DeleteLocalRef(env, jp);
            if (clear_exc(env)) ok = 0;
        }
        (*env)->DeleteGlobalRef(env, cls);
    }
    bridge_leave(vm, attached);
    return ok;
}

int32_t bj_android_start_ocr(const uint8_t *payload, size_t len, uint64_t host, uint64_t token) {
    if (payload == NULL || len == 0u || len > (size_t)INT32_MAX) return 0;
    bool attached = false;
    JNIEnv *env = bridge_env(&attached);
    if (env == NULL) return 0;
    JavaVM *vm = NULL;
    (*env)->GetJavaVM(env, &vm);
    jint ok = 0;
    jclass cls = find_bridge_class(env);
    if (cls != NULL) {
        jmethodID mid = (*env)->GetStaticMethodID(env, cls, "startOcr", "([BJJ)Z");
        if (!clear_exc(env) && mid != NULL) {
            jbyteArray arr = (*env)->NewByteArray(env, (jsize)len);
            if (!clear_exc(env) && arr != NULL) {
                (*env)->SetByteArrayRegion(env, arr, 0, (jsize)len, (const jbyte *)payload);
                if (!clear_exc(env)) {
                    ok = (*env)->CallStaticBooleanMethod(env, cls, mid, arr, (jlong)host, (jlong)token);
                    if (clear_exc(env)) ok = 0;
                }
                (*env)->DeleteLocalRef(env, arr);
            }
        }
        (*env)->DeleteGlobalRef(env, cls);
    }
    bridge_leave(vm, attached);
    return ok;
}

int32_t bj_android_ocr_done(const uint8_t *payload, size_t len) {
    if (payload == NULL || len == 0u || len > (size_t)INT32_MAX) return 0;
    bool attached = false;
    JNIEnv *env = bridge_env(&attached);
    if (env == NULL) return 0;
    JavaVM *vm = NULL;
    (*env)->GetJavaVM(env, &vm);
    jint ok = 0;
    jclass cls = find_bridge_class(env);
    if (cls != NULL) {
        jmethodID mid = (*env)->GetStaticMethodID(env, cls, "ocrDone", "([B)Z");
        if (!clear_exc(env) && mid != NULL) {
            jbyteArray arr = (*env)->NewByteArray(env, (jsize)len);
            if (!clear_exc(env) && arr != NULL) {
                (*env)->SetByteArrayRegion(env, arr, 0, (jsize)len, (const jbyte *)payload);
                if (!clear_exc(env)) {
                    ok = (*env)->CallStaticBooleanMethod(env, cls, mid, arr);
                    if (clear_exc(env)) ok = 0;
                }
                (*env)->DeleteLocalRef(env, arr);
            }
        }
        (*env)->DeleteGlobalRef(env, cls);
    }
    bridge_leave(vm, attached);
    return ok;
}

// Window.adopt support for image uploads from BloodView events: the handle is
// the same opaque Blood handle borrowed by view_event, so adopting it lets the
// shared `Window.upload_image` helper reach the Android image store. The theme
// and min-size calls are no-ops on Android's custom View host.
uint64_t blood_ui_adopt(uint64_t host) { return host; }
uint64_t blood_ui_set_theme(uint64_t host, uint64_t light) { (void)host; (void)light; return 1u; }
uint64_t blood_ui_set_min_size(uint64_t host, uint64_t w, uint64_t h) { (void)host; (void)w; (void)h; return 1u; }
uint64_t blood_ui_capabilities(void) { return 0u; }
uint64_t blood_ui_panel_origin(uint64_t host, float *xy_out) { (void)host; (void)xy_out; return 0u; }
