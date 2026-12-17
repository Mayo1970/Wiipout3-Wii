#define _GNU_SOURCE
#include "wipe/log.h"

#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#ifdef __ANDROID__
#include <android/log.h>
#endif

/* BSD stdio exposes funopen; Darwin has no fopencookie at all. */
#if defined(__APPLE__) || defined(__FreeBSD__)
#define LOG_USE_FUNOPEN 1
#endif
/* Emscripten's stdout/stderr are immutable, and Windows' cannot be
 * replaced; the Switch has no writev. There the host or console owns
 * routing, without marks or tones. */
#if !defined(__EMSCRIPTEN__) && !defined(_WIN32) && !defined(__SWITCH__) && !defined(__ANDROID__) && !defined(__wii__)
#define LOG_WRAP 1
#include <sys/uio.h>
#include <unistd.h>
#endif

_Thread_local const char *log_mark = "";

void log_name(const char *name)
{
    static _Thread_local char mark[5];
    mark[0] = '[';
    mark[1] = (char)toupper((unsigned char)name[0]);
    mark[2] = ']';
    mark[3] = ' ';
    mark[4] = 0;
    log_mark = mark;
}

static _Thread_local bool quiet;

void log_quiet(void) { quiet = true; }

#ifdef LOG_WRAP
static const char COLORS[][6] = { "\033[37m", "\033[32m", "\033[31m", "\033[33m" };
static const char RESET[] = "\033[0m";

/* streams[0] is stdout; its lines carry the mark of the thread that writes
 * them, so G can print from a thread of the window's process. */
typedef struct {
    FILE *file;
    int fd;
    bool line_start, color;
    LogTone tone;
} LogStream;

static LogStream streams[2];

/* Keep fragmented guest printf calls on one prefixed line. A complete line's
 * prefix, payload and reset share one writev, reducing interleaving between
 * machine processes without allocating or buffering another copy of the text. */
static ssize_t stream_write(void *cookie, const char *buf, size_t len)
{
    LogStream *s = cookie;
    const bool out = s == &streams[0];
    if (out && quiet) return (ssize_t)len;
    const char *mark = out ? log_mark : "";
    const size_t mark_len = strlen(mark);
    size_t pos = 0;
    while (pos < len) {
        const char *nl = memchr(buf + pos, '\n', len - pos);
        size_t text = nl ? (size_t)(nl - (buf + pos)) : len - pos;
        struct iovec parts[5];
        int count = 0;
        if (s->color && text)
            parts[count++] = (struct iovec){ (void *)COLORS[s->tone], sizeof COLORS[0] - 1 };
        if (s->line_start && text && mark_len)
            parts[count++] = (struct iovec){ (void *)mark, mark_len };
        if (text) parts[count++] = (struct iovec){ (void *)(buf + pos), text };
        /* Reset even a partial line: another machine may print next, and a
         * process may exit before it emits the terminating newline. */
        if (s->color && text)
            parts[count++] = (struct iovec){ (void *)RESET, sizeof RESET - 1 };
        if (nl) parts[count++] = (struct iovec){ (void *)nl, 1 };
        int at = 0;
        while (at < count) {
            ssize_t n = writev(s->fd, parts + at, count - at);
            if (n < 0 && errno == EINTR) continue;
            if (n <= 0) return pos ? (ssize_t)pos : -1;
            while (at < count && (size_t)n >= parts[at].iov_len) {
                n -= (ssize_t)parts[at].iov_len;
                at++;
            }
            if (at < count) {
                parts[at].iov_base = (char *)parts[at].iov_base + n;
                parts[at].iov_len -= (size_t)n;
            }
        }
        pos += text + (nl != NULL);
        s->line_start = nl != NULL;
    }
    return (ssize_t)len;
}

static int stream_close(void *cookie)
{
    LogStream *s = cookie;
    return close(s->fd);
}

#ifdef LOG_USE_FUNOPEN
static int stream_write_int(void *cookie, const char *buf, int len)
{
    ssize_t n = stream_write(cookie, buf, (size_t)len);
    return n < 0 ? -1 : (int)n;
}
#endif

void log_install(void)
{
    const char *term = getenv("TERM"), *no_color = getenv("NO_COLOR");
    bool capable = term && *term && strcmp(term, "dumb") && strcmp(term, "unknown")
                   && !(no_color && *no_color);
    for (int i = 0; i < 2; i++) {
        LogStream *s = &streams[i];
        if (s->file) continue;
        int fd = i ? STDERR_FILENO : STDOUT_FILENO;
        s->color = capable && isatty(fd);
        if (i && !s->color) continue;
        s->fd = fcntl(fd, F_DUPFD_CLOEXEC, 0);
        if (s->fd < 0) continue;
#ifdef LOG_USE_FUNOPEN
        FILE *wrapped = funopen(s, NULL, stream_write_int, NULL, stream_close);
#else
        cookie_io_functions_t io = { .write = stream_write, .close = stream_close };
        FILE *wrapped = fopencookie(s, "w", io);
#endif
        if (!wrapped) {
            close(s->fd);
            continue;
        }
        FILE **target = i ? &stderr : &stdout;
        fflush(*target);
        s->line_start = true;
        s->tone = LOG_NEUTRAL;
        s->file = wrapped;
        *target = wrapped;
        setvbuf(wrapped, NULL, i ? _IONBF : _IOLBF, 0);
    }
}

void log_tone(FILE *out, LogTone tone)
{
    for (int i = 0; i < 2; i++) {
        LogStream *s = &streams[i];
        if (s->file != out || !s->color || s->tone == tone) continue;
        /* Flush text while its old tone still applies, including partial lines. */
        fflush(out);
        s->tone = tone;
        return;
    }
}
#elif defined(__SWITCH__)
#include <unistd.h>
/* A homebrew's stdout and stderr go nowhere: keep them on the SD card,
 * beside the settings. Every write to the card is a file system request
 * that blocks its thread, the window's included, so stdout fills a buffer
 * and reaches the card in blocks, after each difference or warning section
 * and at exit. stderr stays unbuffered on the same file, so a message
 * printed before abort() is never lost; only the info lines since the last
 * flush are lost if the process dies without exiting. */
static char stdout_buffer[16384];

void log_install(void)
{
    if (!freopen("sdmc:/switch/ship3out/ship3out.log", "w", stdout)) return;
    setvbuf(stdout, stdout_buffer, _IOFBF, sizeof stdout_buffer);
    fflush(stderr);
    if (dup2(fileno(stdout), STDERR_FILENO) >= 0) setvbuf(stderr, NULL, _IONBF, 0);
}

void log_tone(FILE *out, LogTone tone)
{
    static _Thread_local LogTone section;
    if (out == stderr) {
        /* stderr writes at once: put stdout's earlier lines first. */
        fflush(stdout);
    } else if (out == stdout) {
        /* Flush a difference or warning section when it ends. */
        if (tone == LOG_NEUTRAL && (section == LOG_DIFFERENCE || section == LOG_WARNING)) fflush(stdout);
        section = tone;
    }
}
#else
void log_install(void) {}
void log_tone(FILE *out, LogTone tone) { (void)out; (void)tone; }
#endif

void log_printf(FILE *out, LogTone tone, const char *format, ...)
{
    if (out == stdout && (tone == LOG_WARNING || tone == LOG_DIFFERENCE)) out = stderr;
    va_list args;
    va_start(args, format);
#ifdef __ANDROID__
    const int priority = tone == LOG_DIFFERENCE ? ANDROID_LOG_ERROR :
                         tone == LOG_WARNING ? ANDROID_LOG_WARN : ANDROID_LOG_INFO;
    (void)out;
    __android_log_vprint(priority, "Ship3out", format, args);
#else
    log_tone(out, tone);
    vfprintf(out, format, args);
    log_tone(out, LOG_NEUTRAL);
#endif
    va_end(args);
}
