// Linux desktop host shim for jp.desktop: KWin ScreenShot2 capture over D-Bus
// (loaded dynamically so the build needs no libdbus headers), KDE
// kglobalaccel/desktop-file setup, clipboard, file pickers, curl-backed
// downloads, image conversion fallback and a minimal PNG writer.
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include <signal.h>
#include <dlfcn.h>

#define MAX_OUT 1048576u

// One logical Blood two-call FFI read: the first call (out == NULL or cap == 0)
// runs the side effect and stores the result; the second copies it out without
// running the side effect again. Per-thread so concurrent callers do not
// overwrite one another's pending result.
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
    if (!data || len == 0) { free(data); return 0; }
    g_reply_buf = data;
    g_reply_len = len;
    g_reply_valid = true;
    return len;
}

static size_t reply_copy(uint8_t *out, size_t cap) {
    size_t len = g_reply_len;
    if (out && cap >= len) {
        if (len) memcpy(out, g_reply_buf, len);
        reply_clear();
    }
    return len;
}

static size_t reply_deliver(uint8_t *data, size_t len, uint8_t *out, size_t cap) {
    if (out == NULL || cap == 0) return reply_store(data, len);
    if (g_reply_valid) {
        free(data);
        return reply_copy(out, cap);
    }
    if (data && len > 0 && cap >= len) memcpy(out, data, len);
    free(data);
    return len;
}

static int run_capture_alloc(const char *const argv[], const char *input, size_t input_len,
                             uint8_t **out_buf, size_t *out_len) {
    if (out_buf) *out_buf = NULL;
    if (out_len) *out_len = 0;
    int in_pipe[2] = { -1, -1 }, out_pipe[2] = { -1, -1 };
    if (input && pipe(in_pipe) != 0) return -1;
    if (pipe(out_pipe) != 0) {
        if (input) { close(in_pipe[0]); close(in_pipe[1]); }
        return -1;
    }
    pid_t pid = fork();
    if (pid < 0) {
        if (input) { close(in_pipe[0]); close(in_pipe[1]); }
        close(out_pipe[0]); close(out_pipe[1]);
        return -1;
    }
    if (pid == 0) {
        if (input) { dup2(in_pipe[0], STDIN_FILENO); close(in_pipe[0]); close(in_pipe[1]); }
        dup2(out_pipe[1], STDOUT_FILENO);
        close(out_pipe[0]); close(out_pipe[1]);
        int devnull = open("/dev/null", O_WRONLY);
        if (devnull >= 0) { dup2(devnull, STDERR_FILENO); close(devnull); }
        execvp(argv[0], (char *const *)argv);
        _exit(127);
    }
    if (input) {
        close(in_pipe[0]);
        signal(SIGPIPE, SIG_IGN);
        size_t written = 0;
        while (written < input_len) {
            ssize_t n = write(in_pipe[1], input + written, input_len - written);
            if (n > 0) written += (size_t)n;
            else if (n < 0 && errno == EINTR) continue;
            else break;
        }
        close(in_pipe[1]);
    }
    close(out_pipe[1]);
    size_t cap = 4096;
    size_t total = 0;
    uint8_t *buf = (uint8_t *)malloc(cap);
    if (!buf) { close(out_pipe[0]); waitpid(pid, NULL, 0); return -1; }
    for (;;) {
        if (total + 4096 > cap) {
            size_t next_cap = cap * 2;
            while (next_cap < total + 4096) next_cap *= 2;
            uint8_t *grown = (uint8_t *)realloc(buf, next_cap);
            if (!grown) { free(buf); close(out_pipe[0]); waitpid(pid, NULL, 0); return -1; }
            buf = grown;
            cap = next_cap;
        }
        ssize_t n = read(out_pipe[0], buf + total, cap - total);
        if (n > 0) total += (size_t)n;
        else if (n < 0 && errno == EINTR) continue;
        else break;
    }
    close(out_pipe[0]);
    int status = 0;
    for (;;) {
        pid_t done = waitpid(pid, &status, 0);
        if (done == pid) break;
        if (done < 0 && errno == EINTR) continue;
        status = 0;
        break;
    }
    if (out_len) *out_len = total;
    if (out_buf) *out_buf = buf;
    else free(buf);
    if (!WIFEXITED(status)) return 1;
    int code = WEXITSTATUS(status);
    if (code == 0) return 0;
    return code == 127 ? 127 : 1;
}

static int run_capture(const char *const argv[], const char *input, size_t input_len,
                       uint8_t *out, size_t cap, size_t *out_len) {
    uint8_t *buf = NULL;
    size_t len = 0;
    int rc = run_capture_alloc(argv, input, input_len, &buf, &len);
    if (out && cap >= len && len) memcpy(out, buf, len);
    free(buf);
    if (out_len) *out_len = len;
    return rc;
}

static int run_capture_cached(const char *const argv[], bool trim_newlines,
                              uint8_t *out, size_t cap, size_t *out_len) {
    if (out_len) *out_len = 0;
    if (out != NULL && cap > 0 && g_reply_valid) {
        size_t len = reply_copy(out, cap);
        if (out_len) *out_len = len;
        return 0;
    }
    uint8_t *buf = NULL;
    size_t len = 0;
    int rc = run_capture_alloc(argv, NULL, 0, &buf, &len);
    if (rc != 0) {
        free(buf);
        return rc;
    }
    if (trim_newlines) {
        while (len > 0 && (buf[len - 1] == '\n' || buf[len - 1] == '\r')) len--;
    }
    if (out == NULL || cap == 0) {
        if (out_len) *out_len = reply_store(buf, len);
        return 0;
    }
    if (buf && len > 0 && cap >= len) memcpy(out, buf, len);
    free(buf);
    if (out_len) *out_len = len;
    return 0;
}

static int run_simple(const char *const argv[]) {
    size_t ignored = 0;
    return run_capture(argv, NULL, 0, NULL, 0, &ignored);
}

// Run a host tool without the AppImage/GPU environment. Host KDE tools such as
// kbuildsycoca6 must link against the host's Qt libraries, not our AppDir ones.
static int run_simple_clean(const char *const argv[]) {
    pid_t pid = fork();
    if (pid < 0) return -1;
    if (pid == 0) {
        unsetenv("LD_LIBRARY_PATH");
        unsetenv("APPDIR");
        unsetenv("APPIMAGE");
        unsetenv("ARGV0");
        int devnull = open("/dev/null", O_RDWR);
        if (devnull >= 0) {
            dup2(devnull, STDIN_FILENO);
            dup2(devnull, STDOUT_FILENO);
            dup2(devnull, STDERR_FILENO);
            close(devnull);
        }
        execvp(argv[0], (char *const *)argv);
        _exit(127);
    }
    int status = 0;
    for (;;) {
        pid_t done = waitpid(pid, &status, 0);
        if (done == pid) break;
        if (done < 0 && errno == EINTR) continue;
        status = 0;
        break;
    }
    return (WIFEXITED(status) && WEXITSTATUS(status) == 0) ? 0 : 1;
}

// Launch a host KDE GUI tool detached from this process, without the
// AppImage/GPU environment. A close-on-exec pipe reports whether execvp
// succeeded so callers can try the next available. The tool survives this
// process (double fork) and never leaves a zombie.
static bool spawn_detached_clean(const char *const argv[]) {
    int fds[2];
    if (pipe(fds) != 0) return false;
    pid_t pid = fork();
    if (pid < 0) {
        close(fds[0]);
        close(fds[1]);
        return false;
    }
    if (pid == 0) {
        close(fds[0]);
        setsid();
        pid_t grand = fork();
        if (grand < 0) {
            int err = errno;
            ssize_t ignored = write(fds[1], &err, sizeof err);
            (void)ignored;
            _exit(127);
        }
        if (grand > 0) {
            close(fds[1]);
            _exit(0);
        }
        (void)fcntl(fds[1], F_SETFD, FD_CLOEXEC);
        unsetenv("LD_LIBRARY_PATH");
        unsetenv("APPDIR");
        unsetenv("APPIMAGE");
        unsetenv("ARGV0");
        int devnull = open("/dev/null", O_RDWR);
        if (devnull >= 0) {
            dup2(devnull, STDIN_FILENO);
            dup2(devnull, STDOUT_FILENO);
            dup2(devnull, STDERR_FILENO);
            close(devnull);
        }
        execvp(argv[0], (char *const *)argv);
        int err = errno;
        ssize_t ignored = write(fds[1], &err, sizeof err);
        (void)ignored;
        _exit(127);
    }
    close(fds[1]);
    int status = 0;
    for (;;) {
        pid_t done = waitpid(pid, &status, 0);
        if (done == pid) break;
        if (done < 0 && errno == EINTR) continue;
        status = 0;
        break;
    }
    if (!WIFEXITED(status) || WEXITSTATUS(status) != 0) {
        close(fds[0]);
        return false;
    }
    int err = 0;
    ssize_t n;
    for (;;) {
        n = read(fds[0], &err, sizeof err);
        if (n < 0 && errno == EINTR) continue;
        break;
    }
    close(fds[0]);
    return n == 0;
}

static void canonical_path(const char *in, char *out, size_t cap) {
    char resolved[4096];
    if (realpath(in, resolved) != NULL && strlen(resolved) < cap) {
        snprintf(out, cap, "%s", resolved);
    } else {
        snprintf(out, cap, "%s", in);
    }
}

int32_t desktop_fetch(const uint8_t *url, size_t url_len, const uint8_t *dest, size_t dest_len) {
    if (!url || !dest || url_len >= 4096 || dest_len >= 4096) return 0;
    char u[4096], d[4096];
    memcpy(u, url, url_len); u[url_len] = 0;
    memcpy(d, dest, dest_len); d[dest_len] = 0;
    const char *argv[] = { "curl", "-fsSL", "--connect-timeout", "15", "-o", d, u, NULL };
    return run_simple(argv) == 0 ? 1 : 0;
}

int32_t desktop_convert_image(const uint8_t *src, size_t src_len, const uint8_t *dst, size_t dst_len) {
    if (!src || !dst || src_len >= 4096 || dst_len >= 4096) return 0;
    char s[4096], d[4096];
    memcpy(s, src, src_len); s[src_len] = 0;
    memcpy(d, dst, dst_len); d[dst_len] = 0;
    const char *argv1[] = { "djxl", s, d, NULL };
    if (run_simple(argv1) == 0) return 1;
    const char *argv2[] = { "magick", s, d, NULL };
    if (run_simple(argv2) == 0) return 1;
    const char *argv3[] = { "convert", s, d, NULL };
    return run_simple(argv3) == 0 ? 1 : 0;
}

int32_t desktop_clipboard_write(const uint8_t *label, size_t label_len,
                                const uint8_t *value, size_t value_len) {
    (void)label; (void)label_len;
    if (!value) value_len = 0;
    const char *wl[] = { "wl-copy", "--type", "text/plain", NULL };
    if (run_capture(wl, (const char *)value, value_len, NULL, 0, NULL) == 0) return 1;
    const char *xclip[] = { "xclip", "-selection", "clipboard", NULL };
    if (run_capture(xclip, (const char *)value, value_len, NULL, 0, NULL) == 0) return 1;
    const char *xsel[] = { "xsel", "--clipboard", "--input", NULL };
    return run_capture(xsel, (const char *)value, value_len, NULL, 0, NULL) == 0 ? 1 : 0;
}

size_t desktop_clipboard_read(uint8_t *out, size_t cap) {
    size_t len = 0;
    const char *wl[] = { "wl-paste", "--no-newline", "--type", "text/plain", NULL };
    if (run_capture_cached(wl, false, out, cap, &len) == 0 && len > 0) return len;
    const char *xclip[] = { "xclip", "-selection", "clipboard", "-o", NULL };
    if (run_capture_cached(xclip, false, out, cap, &len) == 0 && len > 0) return len;
    const char *xsel[] = { "xsel", "--clipboard", "--output", NULL };
    if (run_capture_cached(xsel, false, out, cap, &len) == 0 && len > 0) return len;
    return 0;
}

size_t desktop_pick_file(const uint8_t *title, size_t title_len,
                         const uint8_t *ext_csv, size_t ext_len,
                         uint8_t *out, size_t cap) {
    char t[512] = "Select file";
    if (title && title_len < sizeof(t)) { memcpy(t, title, title_len); t[title_len] = 0; }
    char ext[256] = "";
    if (ext_csv && ext_len < sizeof(ext)) { memcpy(ext, ext_csv, ext_len); ext[ext_len] = 0; }
    size_t len = 0;
    const char *zenity[] = { "zenity", "--file-selection", "--title", t, NULL };
    if (run_capture_cached(zenity, true, out, cap, &len) == 0) return len;
    const char *kdialog[] = { "kdialog", "--getopenfilename", ".", "*", "--title", t, NULL };
    if (run_capture_cached(kdialog, true, out, cap, &len) == 0) return len;
    (void)ext;
    return 0;
}

size_t desktop_save_file(const uint8_t *default_name, size_t name_len,
                         const uint8_t *ext_csv, size_t ext_len,
                         uint8_t *out, size_t cap) {
    char name[512] = "export.txt";
    if (default_name && name_len < sizeof(name)) { memcpy(name, default_name, name_len); name[name_len] = 0; }
    char ext[256] = "";
    if (ext_csv && ext_len < sizeof(ext)) { memcpy(ext, ext_csv, ext_len); ext[ext_len] = 0; }
    size_t len = 0;
    const char *zenity[] = { "zenity", "--file-selection", "--save", "--confirm-overwrite", "--filename", name, NULL };
    if (run_capture_cached(zenity, true, out, cap, &len) == 0) return len;
    const char *kdialog[] = { "kdialog", "--getsavefilename", name, "*", NULL };
    if (run_capture_cached(kdialog, true, out, cap, &len) == 0) return len;
    (void)ext;
    return 0;
}

int32_t desktop_open_url(const uint8_t *url, size_t url_len) {
    if (!url || url_len >= 4096) return 0;
    char u[4096];
    memcpy(u, url, url_len); u[url_len] = 0;
    const char *argv[] = { "xdg-open", u, NULL };
    return run_simple(argv) == 0 ? 1 : 0;
}

int32_t desktop_share_text(const uint8_t *text, size_t text_len) {
    return desktop_clipboard_write(NULL, 0, text, text_len);
}

// ---------------------------------------------------------------------------
// Dynamic libdbus-1
// ---------------------------------------------------------------------------

typedef struct DBusError {
    const char *name;
    const char *message;
    unsigned int dummy1, dummy2, dummy3, dummy4, dummy5;
    void *padding1;
} DBusError;

typedef struct DbusApi {
    void *lib;
    void *(*bus_get)(int, DBusError *);
    void (*error_init)(DBusError *);
    void (*error_free)(DBusError *);
    int (*error_is_set)(DBusError *);
    void *(*message_new_method_call)(const char *, const char *, const char *, const char *);
    void (*message_unref)(void *);
    int (*message_iter_init_append)(void *, void *);
    int (*message_iter_init)(void *, void *);
    int (*message_iter_open_container)(void *, int, const char *, void *);
    int (*message_iter_close_container)(void *, void *);
    int (*message_iter_append_basic)(void *, int, const void *);
    int (*message_iter_get_arg_type)(void *);
    void (*message_iter_recurse)(void *, void *);
    void (*message_iter_get_basic)(void *, void *);
    int (*message_iter_next)(void *);
    void *(*connection_send_with_reply_and_block)(void *, void *, int, DBusError *);
    void (*connection_unref)(void *);
    const char *(*message_get_error_name)(void *);
} DbusApi;

static DbusApi g_dbus;
static bool g_dbus_loaded = false;
static bool g_dbus_ok = false;

static void *sym(void *lib, const char *name) {
    return dlsym(lib, name);
}

static bool load_dbus(void) {
    if (g_dbus_loaded) return g_dbus_ok;
    g_dbus_loaded = true;
    void *lib = dlopen("libdbus-1.so.3", RTLD_NOW | RTLD_LOCAL);
    if (!lib) lib = dlopen("libdbus-1.so", RTLD_NOW | RTLD_LOCAL);
    if (!lib) return false;
    g_dbus.lib = lib;
#define LOAD(field, name) g_dbus.field = (void *)sym(lib, name); if (!g_dbus.field) return false;
    LOAD(bus_get, "dbus_bus_get")
    LOAD(error_init, "dbus_error_init")
    LOAD(error_free, "dbus_error_free")
    LOAD(error_is_set, "dbus_error_is_set")
    LOAD(message_new_method_call, "dbus_message_new_method_call")
    LOAD(message_unref, "dbus_message_unref")
    LOAD(message_iter_init_append, "dbus_message_iter_init_append")
    LOAD(message_iter_init, "dbus_message_iter_init")
    LOAD(message_iter_open_container, "dbus_message_iter_open_container")
    LOAD(message_iter_close_container, "dbus_message_iter_close_container")
    LOAD(message_iter_append_basic, "dbus_message_iter_append_basic")
    LOAD(message_iter_get_arg_type, "dbus_message_iter_get_arg_type")
    LOAD(message_iter_recurse, "dbus_message_iter_recurse")
    LOAD(message_iter_get_basic, "dbus_message_iter_get_basic")
    LOAD(message_iter_next, "dbus_message_iter_next")
    LOAD(connection_send_with_reply_and_block, "dbus_connection_send_with_reply_and_block")
    LOAD(connection_unref, "dbus_connection_unref")
    LOAD(message_get_error_name, "dbus_message_get_error_name")
#undef LOAD
    g_dbus_ok = true;
    return true;
}

#define DBUS_TYPE_INVALID 0
#define DBUS_TYPE_BOOLEAN 98
#define DBUS_TYPE_INT32 105
#define DBUS_TYPE_UINT32 117
#define DBUS_TYPE_STRING 115
#define DBUS_TYPE_UNIX_FD 104
#define DBUS_TYPE_ARRAY 97
#define DBUS_TYPE_DICT_ENTRY 101
#define DBUS_TYPE_VARIANT 118
#define DBUS_BUS_SESSION 0

// Opaque scratch big enough for DBusMessageIter (live fields are much smaller).
typedef struct { uint64_t raw[32]; } Iter;

static bool append_basic_str(Iter *it, const char *s) {
    return g_dbus.message_iter_append_basic(it, DBUS_TYPE_STRING, &s) != 0;
}

static bool kv_u32(Iter *it, const char *key, uint32_t type, const void *val) {
    Iter entry, var;
    if (!g_dbus.message_iter_open_container(it, DBUS_TYPE_DICT_ENTRY, NULL, &entry)) return false;
    if (!append_basic_str(&entry, key)) return false;
    const char *sig = type == DBUS_TYPE_BOOLEAN ? "b" : (type == DBUS_TYPE_INT32 ? "i" : "u");
    if (!g_dbus.message_iter_open_container(&entry, DBUS_TYPE_VARIANT, sig, &var)) return false;
    if (!g_dbus.message_iter_append_basic(&var, type, val)) return false;
    if (!g_dbus.message_iter_close_container(&entry, &var)) return false;
    if (!g_dbus.message_iter_close_container(it, &entry)) return false;
    return true;
}

static uint32_t reply_field_u32(void *reply, const char *want, bool *found) {
    Iter it, arr, entry, var;
    *found = false;
    if (!g_dbus.message_iter_init(reply, &it)) return 0;
    if (g_dbus.message_iter_get_arg_type(&it) != DBUS_TYPE_ARRAY) return 0;
    g_dbus.message_iter_recurse(&it, &arr);
    while (g_dbus.message_iter_get_arg_type(&arr) == DBUS_TYPE_DICT_ENTRY) {
        g_dbus.message_iter_recurse(&arr, &entry);
        if (g_dbus.message_iter_get_arg_type(&entry) == DBUS_TYPE_STRING) {
            const char *key = NULL;
            g_dbus.message_iter_get_basic(&entry, &key);
            if (g_dbus.message_iter_next(&entry) && g_dbus.message_iter_get_arg_type(&entry) == DBUS_TYPE_VARIANT) {
                g_dbus.message_iter_recurse(&entry, &var);
                if (key && strcmp(key, want) == 0) {
                    int t = g_dbus.message_iter_get_arg_type(&var);
                    if (t == DBUS_TYPE_UINT32) {
                        uint32_t v = 0;
                        g_dbus.message_iter_get_basic(&var, &v);
                        *found = true;
                        return v;
                    }
                    if (t == DBUS_TYPE_INT32) {
                        int32_t v = 0;
                        g_dbus.message_iter_get_basic(&var, &v);
                        *found = true;
                        return (uint32_t)v;
                    }
                }
            }
        }
        if (!g_dbus.message_iter_next(&arr)) break;
    }
    return 0;
}

static int capture_kwin(uint32_t *out_w, uint32_t *out_h, uint8_t **out_rgba) {
    if (!load_dbus()) return -1;
    int sv[2];
    if (socketpair(AF_UNIX, SOCK_STREAM, 0, sv) != 0) return -1;
    struct timeval tv = { .tv_sec = 20, .tv_usec = 0 };
    setsockopt(sv[0], SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    DBusError err;
    g_dbus.error_init(&err);
    void *conn = g_dbus.bus_get(DBUS_BUS_SESSION, &err);
    if (!conn || g_dbus.error_is_set(&err)) {
        if (g_dbus.error_is_set(&err)) g_dbus.error_free(&err);
        close(sv[0]); close(sv[1]);
        return -2;
    }
    void *msg = g_dbus.message_new_method_call("org.kde.KWin", "/org/kde/KWin/ScreenShot2",
        "org.kde.KWin.ScreenShot2", "CaptureActiveWindow");
    if (!msg) { g_dbus.connection_unref(conn); close(sv[0]); close(sv[1]); return -3; }
    Iter it, arr;
    g_dbus.message_iter_init_append(msg, &it);
    g_dbus.message_iter_open_container(&it, DBUS_TYPE_ARRAY, "{sv}", &arr);
    uint32_t native_res = 1u, shadow = 0u;
    kv_u32(&arr, "native-resolution", DBUS_TYPE_BOOLEAN, &native_res);
    kv_u32(&arr, "include-shadow", DBUS_TYPE_BOOLEAN, &shadow);
    g_dbus.message_iter_close_container(&it, &arr);
    int32_t fd = sv[1];
    g_dbus.message_iter_append_basic(&it, DBUS_TYPE_UNIX_FD, &fd);
    void *reply = g_dbus.connection_send_with_reply_and_block(conn, msg, 25000, &err);
    g_dbus.message_unref(msg);
    close(sv[1]);
    if (!reply || g_dbus.error_is_set(&err)) {
        if (g_dbus.error_is_set(&err)) g_dbus.error_free(&err);
        g_dbus.connection_unref(conn);
        close(sv[0]);
        return -4;
    }
    const char *errname = g_dbus.message_get_error_name(reply);
    if (errname && errname[0]) {
        g_dbus.message_unref(reply);
        g_dbus.connection_unref(conn);
        close(sv[0]);
        return -5;
    }
    bool ok = false;
    uint32_t width = reply_field_u32(reply, "width", &ok);
    if (!ok) { width = 0; }
    uint32_t height = reply_field_u32(reply, "height", &ok);
    uint32_t stride = reply_field_u32(reply, "stride", &ok);
    uint32_t format = reply_field_u32(reply, "format", &ok);
    g_dbus.message_unref(reply);
    g_dbus.connection_unref(conn);
    if (!width || !height || stride < width * 4u) { close(sv[0]); return -6; }
    size_t total = (size_t)stride * height;
    uint8_t *raw = malloc(total);
    if (!raw) { close(sv[0]); return -7; }
    size_t got = 0;
    while (got < total) {
        ssize_t n = read(sv[0], raw + got, total - got);
        if (n <= 0) break;
        got += (size_t)n;
    }
    close(sv[0]);
    if (got != total) { free(raw); return -8; }
    uint8_t *rgba = malloc((size_t)width * height * 4u);
    if (!rgba) { free(raw); return -9; }
    bool bgra = format == 4u || format == 5u || format == 6u;
    bool premul = format == 6u || format == 18u;
    bool opaque = format == 4u || format == 16u;
    for (uint32_t y = 0; y < height; y++) {
        const uint8_t *row = raw + (size_t)y * stride;
        for (uint32_t x = 0; x < width; x++) {
            uint8_t p0 = row[x * 4u], p1 = row[x * 4u + 1u], p2 = row[x * 4u + 2u], p3 = row[x * 4u + 3u];
            uint8_t r = bgra ? p2 : p0;
            uint8_t g = p1;
            uint8_t b = bgra ? p0 : p2;
            uint8_t a = opaque ? 255u : p3;
            if (!opaque) {
                if (premul) {
                    r = (uint8_t)(r + (255u - a));
                    g = (uint8_t)(g + (255u - a));
                    b = (uint8_t)(b + (255u - a));
                } else {
                    r = (uint8_t)(((unsigned)r * a + 255u * (255u - a)) / 255u);
                    g = (uint8_t)(((unsigned)g * a + 255u * (255u - a)) / 255u);
                    b = (uint8_t)(((unsigned)b * a + 255u * (255u - a)) / 255u);
                }
            }
            size_t o = ((size_t)y * width + x) * 4u;
            rgba[o] = r; rgba[o + 1] = g; rgba[o + 2] = b; rgba[o + 3] = 255u;
        }
    }
    free(raw);
    *out_w = width; *out_h = height; *out_rgba = rgba;
    return 0;
}

size_t desktop_capture(uint8_t *out, size_t cap) {
    if (out != NULL && cap > 0 && g_reply_valid) return reply_copy(out, cap);
    uint32_t w = 0, h = 0;
    uint8_t *rgba = NULL;
    if (capture_kwin(&w, &h, &rgba) != 0 || !rgba) return 0;
    size_t need = 8u + (size_t)w * h * 4u;
    uint8_t *blob = (uint8_t *)malloc(need);
    if (!blob) { free(rgba); return 0; }
    blob[0] = (uint8_t)(w & 0xFF); blob[1] = (uint8_t)((w >> 8) & 0xFF);
    blob[2] = (uint8_t)((w >> 16) & 0xFF); blob[3] = (uint8_t)((w >> 24) & 0xFF);
    blob[4] = (uint8_t)(h & 0xFF); blob[5] = (uint8_t)((h >> 8) & 0xFF);
    blob[6] = (uint8_t)((h >> 16) & 0xFF); blob[7] = (uint8_t)((h >> 24) & 0xFF);
    memcpy(blob + 8u, rgba, (size_t)w * h * 4u);
    free(rgba);
    return reply_deliver(blob, need, out, cap);
}

// ---------------------------------------------------------------------------
// Minimal PNG writer (uncompressed zlib stored blocks)
// ---------------------------------------------------------------------------

static uint32_t crc_table[256];
static bool crc_ready = false;

static void crc_init(void) {
    if (crc_ready) return;
    crc_ready = true;
    for (uint32_t n = 0; n < 256; n++) {
        uint32_t c = n;
        for (int k = 0; k < 8; k++) c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
        crc_table[n] = c;
    }
}

static uint32_t crc32_buf(const uint8_t *p, size_t n) {
    crc_init();
    uint32_t c = 0xFFFFFFFFu;
    for (size_t i = 0; i < n; i++) c = crc_table[(c ^ p[i]) & 0xFFu] ^ (c >> 8);
    return c ^ 0xFFFFFFFFu;
}

static uint32_t adler32_buf(const uint8_t *p, size_t n) {
    uint32_t a = 1, b = 0;
    for (size_t i = 0; i < n; i++) { a = (a + p[i]) % 65521u; b = (b + a) % 65521u; }
    return (b << 16) | a;
}

static void put_be32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16); p[2] = (uint8_t)(v >> 8); p[3] = (uint8_t)v;
}

static void png_chunk(FILE *f, const char *type, const uint8_t *data, size_t len) {
    uint8_t hdr[8];
    put_be32(hdr, (uint32_t)len);
    memcpy(hdr + 4, type, 4);
    fwrite(hdr, 1, 8, f);
    if (len) fwrite(data, 1, len, f);
    uint8_t *tmp = malloc(len + 4u);
    if (tmp) {
        memcpy(tmp, type, 4);
        if (len) memcpy(tmp + 4u, data, len);
        uint8_t crc[4];
        put_be32(crc, crc32_buf(tmp, len + 4u));
        fwrite(crc, 1, 4, f);
        free(tmp);
    }
}

int32_t desktop_save_png(const uint8_t *path, size_t path_len, uint32_t w, uint32_t h, const uint8_t *rgba, size_t rgba_len) {
    if (!path || path_len >= 4096 || !rgba || !w || !h || rgba_len < (size_t)w * h * 4u) return 0;
    char p[4096];
    memcpy(p, path, path_len); p[path_len] = 0;
    FILE *f = fopen(p, "wb");
    if (!f) return 0;
    static const uint8_t sig[8] = { 137, 80, 78, 71, 13, 10, 26, 10 };
    fwrite(sig, 1, 8, f);
    uint8_t ihdr[13];
    put_be32(ihdr, w); put_be32(ihdr + 4, h);
    ihdr[8] = 8; ihdr[9] = 6; ihdr[10] = 0; ihdr[11] = 0; ihdr[12] = 0;
    png_chunk(f, "IHDR", ihdr, sizeof(ihdr));
    size_t stride = (size_t)w * 4u;
    size_t filtered_len = (stride + 1u) * h;
    uint8_t *filtered = malloc(filtered_len);
    if (!filtered) { fclose(f); return 0; }
    for (uint32_t y = 0; y < h; y++) {
        filtered[y * (stride + 1u)] = 0;
        memcpy(filtered + y * (stride + 1u) + 1u, rgba + (size_t)y * stride, stride);
    }
    size_t nblocks = (filtered_len + 65534u) / 65535u;
    size_t zlen = 2u + filtered_len + nblocks * 5u + 4u;
    uint8_t *z = malloc(zlen);
    if (!z) { free(filtered); fclose(f); return 0; }
    size_t zp = 0;
    z[zp++] = 0x78; z[zp++] = 0x01;
    size_t at = 0;
    while (at < filtered_len) {
        size_t n = filtered_len - at;
        if (n > 65535u) n = 65535u;
        z[zp++] = (at + n >= filtered_len) ? 1u : 0u;
        z[zp++] = (uint8_t)(n & 0xFF); z[zp++] = (uint8_t)((n >> 8) & 0xFF);
        uint16_t nn = (uint16_t)n;
        z[zp++] = (uint8_t)(~nn & 0xFF); z[zp++] = (uint8_t)((~nn >> 8) & 0xFF);
        memcpy(z + zp, filtered + at, n);
        zp += n;
        at += n;
    }
    uint32_t adler = adler32_buf(filtered, filtered_len);
    put_be32(z + zp, adler); zp += 4;
    free(filtered);
    png_chunk(f, "IDAT", z, zp);
    free(z);
    png_chunk(f, "IEND", NULL, 0);
    fclose(f);
    return 1;
}

// ---------------------------------------------------------------------------
// KDE desktop file + global shortcut registration
// ---------------------------------------------------------------------------

static const char *applications_dir(void) {
    static char buf[4096];
    const char *xdg = getenv("XDG_DATA_HOME");
    if (xdg && xdg[0]) {
        snprintf(buf, sizeof(buf), "%s/applications", xdg);
        return buf;
    }
    const char *home = getenv("HOME");
    if (!home) home = "/tmp";
    snprintf(buf, sizeof(buf), "%s/.local/share/applications", home);
    return buf;
}

static void ensure_dir(const char *path) {
    char tmp[4096];
    snprintf(tmp, sizeof(tmp), "%s", path);
    for (char *p = tmp + 1; *p; p++) {
        if (*p == '/') {
            *p = 0;
            mkdir(tmp, 0777);
            *p = '/';
        }
    }
    mkdir(tmp, 0777);
}

static void write_file(const char *path, const char *content) {
    FILE *f = fopen(path, "wb");
    if (!f) return;
    fwrite(content, 1, strlen(content), f);
    fclose(f);
}

static int32_t key_sequence(const char *combo, int32_t *out) {
    const int32_t SHIFT = 0x02000000, CTRL = 0x04000000, ALT = 0x08000000, META = 0x10000000;
    const int32_t KEY_PRINT = 0x01000009;
    int32_t mods = 0, key = -1;
    char buf[128];
    snprintf(buf, sizeof(buf), "%s", combo);
    char *save = NULL;
    for (char *part = strtok_r(buf, "+", &save); part; part = strtok_r(NULL, "+", &save)) {
        while (*part == ' ') part++;
        char *end = part + strlen(part);
        while (end > part && end[-1] == ' ') *--end = 0;
        for (char *p = part; *p; p++) if (*p >= 'A' && *p <= 'Z') *p = (char)(*p - 'A' + 'a');
        if (!strcmp(part, "shift")) mods |= SHIFT;
        else if (!strcmp(part, "ctrl") || !strcmp(part, "control")) mods |= CTRL;
        else if (!strcmp(part, "alt")) mods |= ALT;
        else if (!strcmp(part, "meta") || !strcmp(part, "super") || !strcmp(part, "win")) mods |= META;
        else if (!strcmp(part, "print") || !strcmp(part, "printscreen")) key = KEY_PRINT;
        else if (strlen(part) == 1) {
            char c = part[0];
            if (c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');
            key = (int32_t)(unsigned char)c;
        } else return 0;
    }
    if (key < 0) return 0;
    *out = mods | key;
    return 1;
}

static void append_str_array(Iter *it, const char *const *items, size_t n) {
    Iter arr;
    g_dbus.message_iter_open_container(it, DBUS_TYPE_ARRAY, "s", &arr);
    for (size_t i = 0; i < n; i++) append_basic_str(&arr, items[i]);
    g_dbus.message_iter_close_container(it, &arr);
}

static int32_t register_live_shortcut(const char *combo) {
    if (!load_dbus()) return -1;
    int32_t key = 0;
    if (!key_sequence(combo, &key)) return -1;
    DBusError err;
    g_dbus.error_init(&err);
    void *conn = g_dbus.bus_get(DBUS_BUS_SESSION, &err);
    if (!conn || g_dbus.error_is_set(&err)) {
        if (g_dbus.error_is_set(&err)) g_dbus.error_free(&err);
        return -1;
    }
    // doRegister(desktop id, name, "", "")
    {
        void *msg = g_dbus.message_new_method_call("org.kde.kglobalaccel", "/kglobalaccel",
            "org.kde.KGlobalAccel", "doRegister");
        Iter it;
        g_dbus.message_iter_init_append(msg, &it);
        const char *id = "net.local.instantjpdict.desktop";
        const char *name = "InstantJPDict: Capture Window";
        const char *empty = "";
        const char *items[4] = { id, name, empty, empty };
        append_str_array(&it, items, 4);
        void *reply = g_dbus.connection_send_with_reply_and_block(conn, msg, 5000, &err);
        g_dbus.message_unref(msg);
        if (reply) g_dbus.message_unref(reply);
        if (g_dbus.error_is_set(&err)) g_dbus.error_free(&err);
    }
    {
        void *msg = g_dbus.message_new_method_call("org.kde.kglobalaccel", "/kglobalaccel",
            "org.kde.KGlobalAccel", "unregister");
        Iter it;
        g_dbus.message_iter_init_append(msg, &it);
        append_basic_str(&it, "net.local.instantjpdict.desktop");
        append_basic_str(&it, "");
        void *reply = g_dbus.connection_send_with_reply_and_block(conn, msg, 5000, &err);
        g_dbus.message_unref(msg);
        if (reply) g_dbus.message_unref(reply);
        if (g_dbus.error_is_set(&err)) g_dbus.error_free(&err);
    }
    int32_t accepted = 0;
    {
        void *msg = g_dbus.message_new_method_call("org.kde.kglobalaccel", "/kglobalaccel",
            "org.kde.KGlobalAccel", "setShortcut");
        Iter it;
        g_dbus.message_iter_init_append(msg, &it);
        const char *id = "net.local.instantjpdict.desktop";
        const char *action = "_launch";
        const char *name = "InstantJPDict: Capture Window";
        const char *items[4] = { id, action, name, name };
        append_str_array(&it, items, 4);
        Iter keys;
        g_dbus.message_iter_open_container(&it, DBUS_TYPE_ARRAY, "i", &keys);
        g_dbus.message_iter_append_basic(&keys, DBUS_TYPE_INT32, &key);
        g_dbus.message_iter_close_container(&it, &keys);
        uint32_t flags = 4u;
        g_dbus.message_iter_append_basic(&it, DBUS_TYPE_UINT32, &flags);
        void *reply = g_dbus.connection_send_with_reply_and_block(conn, msg, 5000, &err);
        g_dbus.message_unref(msg);
        if (reply && !g_dbus.error_is_set(&err)) {
            Iter r, arr;
            if (g_dbus.message_iter_init(reply, &r) && g_dbus.message_iter_get_arg_type(&r) == DBUS_TYPE_ARRAY) {
                g_dbus.message_iter_recurse(&r, &arr);
                if (g_dbus.message_iter_get_arg_type(&arr) == DBUS_TYPE_INT32) {
                    g_dbus.message_iter_get_basic(&arr, &accepted);
                }
            }
        }
        if (reply) g_dbus.message_unref(reply);
        if (g_dbus.error_is_set(&err)) g_dbus.error_free(&err);
    }
    g_dbus.connection_unref(conn);
    return accepted == key ? 1 : 0;
}

static char *existing_shortcut(void) {
    static char combo[128];
    const char *cfg = getenv("XDG_CONFIG_HOME");
    char path[4096];
    if (cfg && cfg[0]) snprintf(path, sizeof(path), "%s/kglobalshortcutsrc", cfg);
    else {
        const char *home = getenv("HOME");
        snprintf(path, sizeof(path), "%s/.config/kglobalshortcutsrc", home ? home : "/tmp");
    }
    FILE *f = fopen(path, "r");
    if (!f) return NULL;
    char line[1024], section[512] = "";
    while (fgets(line, sizeof(line), f)) {
        char *s = line;
        while (*s == ' ' || *s == '\t') s++;
        size_t n = strlen(s);
        while (n > 0 && (s[n - 1] == '\n' || s[n - 1] == '\r' || s[n - 1] == ' ')) s[--n] = 0;
        if (s[0] == '[' && n > 1 && s[n - 1] == ']') {
            snprintf(section, sizeof(section), "%.*s", (int)(n - 2), s + 1);
            continue;
        }
        char *eq = strchr(s, '=');
        if (!eq) continue;
        *eq = 0;
        if (strcmp(s, "_launch") != 0) continue;
        if (!strstr(section, "net.local.instantjpdict.desktop")) continue;
        char *comma = strchr(eq + 1, ',');
        if (comma) *comma = 0;
        if (eq[1] && strcmp(eq + 1, "none") != 0) {
            snprintf(combo, sizeof(combo), "%s", eq + 1);
            fclose(f);
            return combo;
        }
    }
    fclose(f);
    return NULL;
}

static bool alias_is_ours(const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) return true;
    char buf[4096];
    size_t n = fread(buf, 1, sizeof(buf) - 1u, f);
    fclose(f);
    buf[n] = 0;
    return strstr(buf, "X-KDE-DBUS-Restricted-Interfaces") != NULL
        || strstr(buf, "Name=InstantJPDict") != NULL;
}

static bool refresh_service_cache(void) {
    static const char *const tools[] = {
        "kbuildsycoca6", "/usr/bin/kbuildsycoca6",
        "kbuildsycoca5", "/usr/bin/kbuildsycoca5",
    };
    for (size_t i = 0; i < sizeof(tools) / sizeof(tools[0]); i++) {
        const char *argv[] = { tools[i], "--noincremental", NULL };
        if (run_simple_clean(argv) == 0) return true;
    }
    return false;
}

size_t desktop_setup_capture(const uint8_t *launch, size_t launch_len,
                             const uint8_t *runtime, size_t runtime_len,
                             uint8_t *out, size_t cap) {
    if (out != NULL && cap > 0 && g_reply_valid) return reply_copy(out, cap);
    char lexe_raw[4096], rexe_raw[4096], lexe[4096], rexe[4096];
    memcpy(lexe_raw, launch, launch_len < 4095 ? launch_len : 4095);
    lexe_raw[launch_len < 4095 ? launch_len : 4095] = 0;
    memcpy(rexe_raw, runtime, runtime_len < 4095 ? runtime_len : 4095);
    rexe_raw[runtime_len < 4095 ? runtime_len : 4095] = 0;
    canonical_path(lexe_raw, lexe, sizeof(lexe));
    canonical_path(rexe_raw, rexe, sizeof(rexe));
    const char *dir = applications_dir();
    ensure_dir(dir);
    char canonical[4200], alias[4200];
    snprintf(canonical, sizeof(canonical), "%s/net.local.instantjpdict.desktop", dir);
    snprintf(alias, sizeof(alias), "%s/accessibility_daemon.desktop", dir);
    char content[9000];
    snprintf(content, sizeof(content),
        "[Desktop Entry]\nType=Application\nName=InstantJPDict: Capture Window\n"
        "Comment=Capture the focused window and look up Japanese text with InstantJPDict\n"
        "Exec=%s --capture\nTerminal=false\nStartupNotify=false\nNoDisplay=true\n"
        "X-KDE-GlobalAccel-CommandShortcut=true\n"
        "X-KDE-DBUS-Restricted-Interfaces=org.kde.KWin.ScreenShot2\n", lexe);
    write_file(canonical, content);
    if (alias_is_ours(alias)) {
        snprintf(content, sizeof(content),
            "[Desktop Entry]\nType=Application\nName=InstantJPDict Capture (compatibility)\n"
            "Comment=Compatibility alias that authorizes KWin screenshots for InstantJPDict\n"
            "Exec=%s --capture\nTerminal=false\nStartupNotify=false\nNoDisplay=true\n"
            "X-KDE-DBUS-Restricted-Interfaces=org.kde.KWin.ScreenShot2\n", rexe);
        write_file(alias, content);
    }
    (void)refresh_service_cache();
    const char *combo = existing_shortcut();
    int32_t live = 0;
    if (!combo) {
        combo = "Meta+Print";
        live = register_live_shortcut(combo);
        if (live != 1) {
            combo = "Ctrl+Alt+S";
            live = register_live_shortcut(combo);
        }
        if (live != 1) combo = "";
    } else {
        live = register_live_shortcut(combo);
    }
    char text[9000];
    snprintf(text, sizeof(text), "%s\n%s\n%d", canonical, combo, live);
    size_t len = strlen(text);
    uint8_t *copy = (uint8_t *)malloc(len);
    if (!copy) return 0;
    memcpy(copy, text, len);
    return reply_deliver(copy, len, out, cap);
}

size_t desktop_capture_shortcut_status(uint8_t *out, size_t cap) {
    if (out != NULL && cap > 0 && g_reply_valid) return reply_copy(out, cap);
    const char *combo = existing_shortcut();
    if (!combo) return reply_deliver(NULL, 0, out, cap);
    size_t len = strlen(combo);
    uint8_t *copy = (uint8_t *)malloc(len);
    if (!copy) return 0;
    memcpy(copy, combo, len);
    return reply_deliver(copy, len, out, cap);
}

int32_t desktop_open_shortcut_settings(void) {
    // kcm_keys accepts an optional first argument matching a component id and
    // selects that entry; the desktop-file id focuses InstantJPDict directly.
    const char *kcmshell6[] = {
        "kcmshell6", "--args", "net.local.instantjpdict.desktop", "kcm_keys", NULL,
    };
    const char *systemsettings[] = {
        "systemsettings", "--args", "net.local.instantjpdict.desktop", "kcm_keys", NULL,
    };
    const char *kcmshell5[] = { "kcmshell5", "kcm_keys", NULL };
    const char *systemsettings5[] = { "systemsettings5", "kcm_keys", NULL };
    const char *const openers[] = {
        "/usr/bin/kcmshell6", "/usr/bin/systemsettings",
        "/usr/bin/kcmshell5", "/usr/bin/systemsettings5",
    };
    const char *const *tries[] = { kcmshell6, systemsettings, kcmshell5, systemsettings5 };
    for (size_t i = 0; i < sizeof(tries) / sizeof(tries[0]); i++) {
        if (spawn_detached_clean(tries[i])) return 1;
    }
    for (size_t i = 0; i < sizeof(openers) / sizeof(openers[0]); i++) {
        const char *prog = openers[i];
        const char *const *args = i < 2
            ? (i == 0 ? kcmshell6 : systemsettings)
            : (i == 2 ? kcmshell5 : systemsettings5);
        const char *argv[7];
        argv[0] = prog;
        size_t j = 1;
        while (args[j] && j < 6) {
            argv[j] = args[j];
            j++;
        }
        argv[j] = NULL;
        if (spawn_detached_clean(argv)) return 1;
    }
    return 0;
}
