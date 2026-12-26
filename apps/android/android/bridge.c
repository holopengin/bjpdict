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

static jstring new_jstring(JNIEnv *env, const uint8_t *bytes, size_t len) {
    if (bytes == NULL || len == 0) {
        return (*env)->NewStringUTF(env, "");
    }
    char *tmp = (char *)malloc(len + 1u);
    if (tmp == NULL) return NULL;
    memcpy(tmp, bytes, len);
    tmp[len] = '\0';
    jstring out = (*env)->NewStringUTF(env, tmp);
    free(tmp);
    return out;
}

static size_t copy_jstring(JNIEnv *env, jstring value, uint8_t *out, size_t cap) {
    if (value == NULL) return 0;
    const char *utf = (*env)->GetStringUTFChars(env, value, NULL);
    if (utf == NULL) {
        clear_exc(env);
        return 0;
    }
    size_t len = strlen(utf);
    if (out != NULL && cap >= len) memcpy(out, utf, len);
    (*env)->ReleaseStringUTFChars(env, value, utf);
    return len;
}

static size_t copy_jbytes_to_str(JNIEnv *env, jbyteArray arr, uint8_t *out, size_t cap) {
    if (arr == NULL) return 0;
    jsize len = (*env)->GetArrayLength(env, arr);
    if (len <= 0) return 0;
    uint8_t *buf = (uint8_t *)malloc((size_t)len);
    if (buf == NULL) return 0;
    (*env)->GetByteArrayRegion(env, arr, 0, len, (jbyte *)buf);
    if (clear_exc(env)) {
        free(buf);
        return 0;
    }
    if (out != NULL && cap >= (size_t)len) memcpy(out, buf, (size_t)len);
    free(buf);
    return (size_t)len;
}

static size_t bridge_call_string(const char *method, const char *sig,
                                 jvalue *args, int nargs, uint8_t *out, size_t cap) {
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
                    result = copy_jbytes_to_str(env, (jbyteArray)value, out, cap);
                } else {
                    result = copy_jstring(env, (jstring)value, out, cap);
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
    const char *utf = (*env)->GetStringUTFChars(env, jid, NULL);
    if (utf == NULL) return JNI_FALSE;
    jint ok = blood_android_catalog_import((const uint8_t *)utf, strlen(utf));
    (*env)->ReleaseStringUTFChars(env, jid, utf);
    return ok != 0 ? JNI_TRUE : JNI_FALSE;
}

static jboolean jni_catalog_remove(JNIEnv *env, jclass cls, jstring jid) {
    (void)cls;
    if (jid == NULL) return JNI_FALSE;
    const char *utf = (*env)->GetStringUTFChars(env, jid, NULL);
    if (utf == NULL) return JNI_FALSE;
    jint ok = blood_android_catalog_remove((const uint8_t *)utf, strlen(utf));
    (*env)->ReleaseStringUTFChars(env, jid, utf);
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
                    result = copy_jbytes_to_str(env, arr, out, cap);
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
                result = copy_jstring(env, value, out, cap);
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
                result = copy_jstring(env, value, out, cap);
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
                result = copy_jbytes_to_str(env, arr, out, cap);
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
