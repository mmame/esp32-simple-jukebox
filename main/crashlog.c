#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "xtensa_context.h"
#include "esp_app_desc.h"
#include "esp_attr.h"
#include "esp_cpu_utils.h"
#include "esp_debug_helpers.h"
#include "esp_private/panic_internal.h"
#include "esp_system.h"
#include "esp_timer.h"

#include "crashlog.h"

#define MAGIC   0x43524153u
#define DEPTH   14

typedef struct {
    uint32_t magic;
    uint32_t count;         /* crashes since power-up */
    uint32_t uptime_s;
    uint32_t cause;         /* exception number and the address it was about (0..: near 0 = NULL pointer) */
    uint32_t vaddr;
    uint32_t n;
    uint32_t pc[DEPTH];
    char task[16];
    char reason[72];
    char build[24];
} crash_t;

static RTC_NOINIT_ATTR crash_t s_crash;

extern bool g_panic_abort;
extern char *g_panic_abort_details;

void __real_esp_panic_handler(panic_info_t *info);

static void copy_text(char *out, size_t size, const char *s)
{
    size_t i = 0;
    for (; s && s[i] && i + 1 < size; i++)
        out[i] = (s[i] < 0x20 || s[i] > 0x7e || s[i] == '"' || s[i] == '\\') ? ' ' : s[i];
    out[i] = 0;
}

/* Linked in front of the ESP-IDF panic handler (--wrap in CMakeLists.txt). The system is broken at this point:
 * no heap, no locks, no logging. */
void __wrap_esp_panic_handler(panic_info_t *info)
{
    const XtExcFrame *f = info->frame;
    s_crash.count = s_crash.magic == MAGIC ? s_crash.count + 1 : 1;
    s_crash.n = 0;
    s_crash.uptime_s = (uint32_t)(esp_timer_get_time() / 1000000);
    s_crash.cause = f ? (uint32_t)f->exccause : 0;
    s_crash.vaddr = f ? (uint32_t)f->excvaddr : 0;
    copy_text(s_crash.reason, sizeof(s_crash.reason), g_panic_abort ? g_panic_abort_details : info->reason);
    copy_text(s_crash.build, sizeof(s_crash.build), esp_app_get_description()->version);
    s_crash.task[0] = 0;
    s_crash.magic = MAGIC;      /* valid from here on, even if the rest fails */

    TaskHandle_t t = xTaskGetCurrentTaskHandleForCore(info->core);
    if (t)
        copy_text(s_crash.task, sizeof(s_crash.task), pcTaskGetName(t));
    if (f)
    {
        esp_backtrace_frame_t bt = { .pc = f->pc, .sp = f->a1, .next_pc = f->a0, .exc_frame = f };
        bool more = true;
        while (more && s_crash.n < DEPTH)
        {
            s_crash.pc[s_crash.n] = s_crash.n ? esp_cpu_process_stack_pc(bt.pc) : bt.pc;
            s_crash.n++;
            more = bt.next_pc != 0 && esp_backtrace_get_next_frame(&bt);
        }
    }
    __real_esp_panic_handler(info);
}

void crashlog_init(void)
{
    esp_reset_reason_t r = esp_reset_reason();
    if (r == ESP_RST_POWERON || r == ESP_RST_BROWNOUT || s_crash.magic != MAGIC || s_crash.n > DEPTH)
        memset(&s_crash, 0, sizeof(s_crash));
}

void crashlog_text(char *out, size_t size)
{
    out[0] = 0;
    if (s_crash.magic != MAGIC)
        return;
    size_t n = snprintf(out, size, "%u since power-up, last after %u s in task %.15s: %.71s (cause %u, address 0x%08x), build %.23s, at",
                        (unsigned)s_crash.count, (unsigned)s_crash.uptime_s, s_crash.task, s_crash.reason,
                        (unsigned)s_crash.cause, (unsigned)s_crash.vaddr, s_crash.build);
    for (uint32_t i = 0; i < s_crash.n && n < size; i++)
        n += snprintf(out + n, size - n, " %08x", (unsigned)s_crash.pc[i]);
}
